/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "controls.h"

#include "common.h"
#include "ffb.h"
#include "fsutil.h"
#include "lang.h"
#include "port.h"
#include "profile.h"
#include "settings.h"
#include "steering.h"
#include "plat.h"

#include <math.h>
#include <stdarg.h>
#include <strings.h>

/* Bindings use the controller-file pair. Two readings, by the port choice PORT_VITA_PAD_BINDINGS:
   - the Vita's (on): the port's own controller file UserData/Controller/PS Vita.ini, where device 1 is the Vita pad,
     codes 1..8 are stick half-axes and 32 + n is pad button bit n. Device 0 is the PC keyboard; the game writes an
     unbound command as (0, 89) (spec_menus_seance_options 10.5, spec_commandes 1.2), and so does the port. Any other
     pair read from a file (a PC key, another device) is kept as it is and written back unchanged: it is inert there;
   - the game's (off, the PC): the profile's controller file (Current Control File of the PLR), read and written as the
     game does (spec_pc_entrees 2): the pair (type, code), type 0 a key by its DIK position code, type 1 an element of
     one of the three game controllers whose code alone names the controller and the element (the game's interleaved
     table, k_joy_bases below); (0, 89) unbound. The keyboard's modes and repeat, the game's axis curve on each axis of
     each controller, buttons, hats, the capture of the controls page and Basic Controls are the game's.
     With the port choice PORT_ALL_CONTROLLERS (~All Game Controllers, a PC's), the controllers after the game's three
     (JOY4, JOY5...) are bound with the port's type 2: (2, 1000 n + c), n the controller's JOY number, c the game's
     code of the same element on JOY1 (JOY4 B1 = (2, 4013)). The game reads such a pair as bound to nothing and shows
     no name for it (sub_4A6680, sub_4A6EB0), so the file stays readable by the game; off, the port does the same. */
enum { DEV_NONE = 0, DEV_PAD = 1 };
enum { AXIS_FIRST = 1, AXIS_LAST = 8, BUTTON_BASE = 32 };
enum { UNBOUND_CODE = 89 };
/* The game's types (the same numbers as DEV_NONE and DEV_PAD). */
enum { TYPE_KEY = 0, TYPE_JOY = 1, TYPE_JOY_MORE = 2 };
enum { JOY_MORE_STEP = 1000 };

typedef struct Binding {
    int device;
    int code;
} Binding;

/* One command of the controller file (spec_commandes 2): its key ("Control - <key>"), the name the game's controls page
   shows (sub_4A6EF0, one per binding: spec_commandes 1.1, 18 point 4), its number in the game's binding table and flags.
   CMD_HIDDEN keeps a command out of the list (none is: the user's decision of 14 November 2026, every command as in the
   game, the 11 aids included); CMD_QUICK_CHAT takes its shown name from the player file's text (sub_4A55B0). */
enum { CMD_HIDDEN = 1, CMD_QUICK_CHAT = 2 };

typedef struct CmdDef {
    const char *key;
    const char *shown;
    unsigned char internal;
    unsigned char flags;
} CmdDef;

static const CmdDef k_cmds[CTL_COUNT] = {
    {"Accelerate", "Throttle", 0, 0},
    {"Brake", "Brake", 1, 0},
    {"Steer Left", "Steer Left", 2, 0},
    {"Steer Right", "Steer Right", 3, 0},
    {"Shift Up", "Shift Up", 4, 0},
    {"Shift Down", "Shift Down", 5, 0},
    {"Neutral", "Neutral", 6, 0},
    {"Reverse Gear", "Reverse Gear", 32, 0},
    {"First Gear", "First Gear", 33, 0},
    {"Second Gear", "Second Gear", 34, 0},
    {"Third Gear", "Third Gear", 35, 0},
    {"Fourth Gear", "Fourth Gear", 36, 0},
    {"Fifth Gear", "Fifth Gear", 37, 0},
    {"Sixth Gear", "Sixth Gear", 38, 0},
    {"Seventh Gear", "Seventh Gear", 39, 0},
    {"Clutch In", "Clutch", 7, 0},
    {"Toggle AI Control", "Toggle AI Control", 8, 0},
    {"Driver Hot Swap", "Driver Hot Swap", 9, 0},
    {"Passenger Select", "Passenger Select", 10, 0},
    {"Display Mode", "LCD Mode", 11, 0},
    {"Pit Request", "Request Pit", 12, 0},
    {"Pit Menu Up", "LCD Up", 13, 0},
    {"Pit Menu Down", "LCD Down", 14, 0},
    {"Pit Menu Inc", "LCD Increase", 15, 0},
    {"Pit Menu Dec", "LCD Decrease", 16, 0},
    {"TCOverride", "TC Override", 17, 0},
    {"Launch Control", "Launch Control", 18, 0},
    {"Speed Limiter", "Speed Limiter", 19, 0},
    {"Bias Forward", "Brake Bias (F)", 20, 0},
    {"Bias Rearward", "Brake Bias (R)", 21, 0},
    {"Increment Boost", "Increment Boost", 22, 0},
    {"Decrement Boost", "Decrement Boost", 23, 0},
    {"Temporary Boost", "Temporary Boost", 24, 0},
    {"Look Left", "Look Left", 25, 0},
    {"Look Right", "Look Right", 26, 0},
    {"Rear Look", "Look Behind", 27, 0},
    {"Instant Replay", "Instant Replay", 29, 0},
    {"Pause", "Pause", 30, 0},
    {"Restart Race", "Restart Race", 31, 0},
    {"Toggle Free Move", "Toggle Free Move", 40, 0},
    {"Zero Free Move", "Zero Free Move", 41, 0},
    {"Display Vehicle Labels", "Vehicle Labels", 28, 0},
    {"Ignition", "Ignition", 42, 0},
    {"Starter", "Starter", 43, 0},
    {"Horn", "Horn", 44, 0},
    {"Headlights", "Headlights", 45, 0},
    {"Handbrake", "Handbrake", 46, 0},
    {"Look Up", "Look Up", 47, 0},
    {"Look Down", "Look Down", 48, 0},
    {"Look Roll Left", "Look Roll Left", 49, 0},
    {"Look Roll Right", "Look Roll Right", 50, 0},
    {"Adjust Seat Fore", "Adjust Seat Fore", 51, 0},
    {"Adjust Seat Aft", "Adjust Seat Aft", 52, 0},
    {"Adjust Seat Up", "Adjust Seat Up", 53, 0},
    {"Adjust Seat Down", "Adjust Seat Down", 54, 0},
    {"Screenshot", "Screenshot", 73, 0},
    {"Time Acceleration", "Time Acceleration", 74, 0},
    {"Steering Help", "Steering Help", 75, 0},
    {"Opposite Lock", "Opposite Lock", 76, 0},
    {"Braking Help", "Braking Help", 77, 0},
    {"Stability Control", "Stability Control", 78, 0},
    {"Spin Recovery", "Spin Recovery", 79, 0},
    {"Invulnerability", "Invulnerability", 80, 0},
    {"Auto Shifting", "Auto Shifting", 81, 0},
    {"Traction Control", "Traction Control", 82, 0},
    {"Anti-lock Brakes", "Anti-lock Brakes", 83, 0},
    {"Auto Pit Lane", "Auto Pit Lane", 84, 0},
    {"Auto Clutch", "Auto Clutch", 85, 0},
    {"Toggle Mirror", "Toggle Mirror", 55, 0},
    {"Toggle HUD Stats Bar", "Toggle HUD Stats", 56, 0},
    {"Toggle HUD Tachometer", "Toggle HUD Tach", 57, 0},
    {"Cycle HUD MFDs", "Toggle HUD MFD", 58, 0},
    {"Toggle Overlays", "Toggle Overlays", 59, 0},
    {"Realtime Chat", "Realtime Chat", 60, 0},
    {"Quick Chat #1", "Quick Chat #1", 61, CMD_QUICK_CHAT},
    {"Quick Chat #2", "Quick Chat #2", 62, CMD_QUICK_CHAT},
    {"Quick Chat #3", "Quick Chat #3", 63, CMD_QUICK_CHAT},
    {"Quick Chat #4", "Quick Chat #4", 64, CMD_QUICK_CHAT},
    {"Quick Chat #5", "Quick Chat #5", 65, CMD_QUICK_CHAT},
    {"Quick Chat #6", "Quick Chat #6", 66, CMD_QUICK_CHAT},
    {"Quick Chat #7", "Quick Chat #7", 67, CMD_QUICK_CHAT},
    {"Quick Chat #8", "Quick Chat #8", 68, CMD_QUICK_CHAT},
    {"Quick Chat #9", "Quick Chat #9", 69, CMD_QUICK_CHAT},
    {"Quick Chat #10", "Quick Chat #10", 70, CMD_QUICK_CHAT},
    {"Quick Chat #11", "Quick Chat #11", 71, CMD_QUICK_CHAT},
    {"Quick Chat #12", "Quick Chat #12", 72, CMD_QUICK_CHAT},
    {"External Signal Up", "EXT Up", 86, 0},
    {"External Signal Down", "EXT Down", 87, 0},
    {"External Signal Left", "EXT Left", 88, 0},
    {"External Signal Right", "EXT Right", 89, 0},
    {"External Signal Select", "EXT Select", 90, 0},
    {"External Signal Cancel", "EXT Cancel", 91, 0},
    {"View Next Vehicle", "View Next Vehicle", 92, 0},
    {"View Previous Vehicle", "View Previous Vehicle", 93, 0},
    {"View Original Vehicle", "View Original Vehicle", 94, 0},
    {"Driving Cameras", "Driving Cameras", 95, 0},
    {"Onboard Cameras", "Onboard Cameras", 96, 0},
    {"Swingman Camera", "Swingman Camera", 97, 0},
    {"Spectator Cameras", "Spectator Cameras", 98, 0},
    {"Tracking Cameras", "Tracking Cameras", 99, 0},
    {"Swingman Up", "Swingman Up", 100, 0},
    {"Swingman Down", "Swingman Down", 101, 0},
    {"Swingman Left", "Swingman Left", 102, 0},
    {"Swingman Right", "Swingman Right", 103, 0},
    {"Swingman Zoom In", "Swingman Zoom In", 104, 0},
    {"Swingman Zoom Out", "Swingman Zoom Out", 105, 0},
    {"Swingman Reset", "Swingman Reset", 106, 0},
    {"Camera Slow Move", "Cam Move Slowly", 107, 0},
    {"Camera Move Forward", "Cam Move Forward", 108, 0},
    {"Camera Move Backward", "Cam Move Backward", 109, 0},
    {"Camera Move Left", "Cam Move Left", 110, 0},
    {"Camera Move Right", "Cam Move Right", 111, 0},
    {"Camera Move Up", "Cam Move Up", 112, 0},
    {"Camera Move Down", "Cam Move Down", 113, 0},
    {"Camera Tilt Up", "Cam Tilt Up", 114, 0},
    {"Camera Tilt Down", "Cam Tilt Down", 115, 0},
    {"Camera Tilt Left", "Cam Tilt Left", 116, 0},
    {"Camera Tilt Right", "Cam Tilt Right", 117, 0},
    {"Camera Turn Left", "Cam Turn Left", 118, 0},
    {"Camera Turn Right", "Cam Turn Right", 119, 0},
    {"Camera Zoom In", "Cam Zoom In", 120, 0},
    {"Camera Zoom Out", "Cam Zoom Out", 121, 0},
    {"Toggle use of hardware plugins", "Toggle HWPlugin", 122, 0},
    {"Push To Talk Control for Voice Chat", "Voice Chat PTT", 123, 0},
    {"Push To change camera view", "Camera Change", 124, 0},
    {"Reset Force Feedback", "Reset FFB", 125, 0},
    {"Standard Display", "Standard Display", 126, 0},
    {"Pit Display", "Pit Display", 127, 0},
    /* The key "Vehicle Status" is binding 128, which opens the aids page: the game's page shows it "Driving Aids", and
       the other way round (spec_commandes 5). */
    {"Vehicle Status", "Driving Aids", 128, 0},
    {"Driving Aids", "Vehicle Status", 129, 0},
    {"Extra Info", "Extra Info", 130, 0},
    {"Race Info", "Race Info", 131, 0},
    {"Standings Display", "Standings Display", 132, 0},
};

_Static_assert(CTL_COUNT == 133, "the game's controller file has 133 commands");

static const char *const k_axis_names[AXIS_LAST + 1] = {
    "", "Left Stick Left", "Left Stick Right", "Left Stick Up", "Left Stick Down",
    "Right Stick Left", "Right Stick Right", "Right Stick Up", "Right Stick Down",
};

static Binding g_bind[CTL_COUNT];
static int g_bind_game; /* g_bind holds the game's pairs (not the Vita's): game_registration */
static unsigned char g_mode[CTL_COUNT]; /* the read mode of each command (the gears' follow Gear Select Button Hold) */
static int g_gear_hold = -1;            /* Gear Select Button Hold as the modes were last set */
static short g_row_cmd[CTL_COUNT];      /* command index of each row of the list */
static int g_row_count;
static char g_root[PATH_CAP];
static char g_path[PATH_CAP];
static ControlState g_last;
static unsigned char g_was_down[CTL_COUNT];
static float g_test[CTL_COUNT];
static unsigned g_read_us;

/* The wait of POPUP_CONTROL_SET. */
enum { CAP_WAIT, CAP_RESERVED, CAP_DUPLICATE };
static int g_cap_cmd = -1;
static int g_cap_state;
static Binding g_cap_new;
static int g_cap_other;
static unsigned char g_axis_held[AXIS_LAST + 1];

/* The PRESETS list: each controller file as found (its name with its extension, for the order) and as shown. Sized by
   the folders, no cap of the port. */
typedef struct Preset {
    char *file;  /* "LogitechG27.ini" */
    char *shown; /* "LOGITECHG27" on the game's path (sub_4E5700), the name without ".ini" on the Vita's */
} Preset;
static Preset *g_presets;
static int g_preset_count, g_preset_cap;
static int g_preset_pick;

/* ---- the game's pairs (PORT_VITA_PAD_BINDINGS off: the PC), state ---- */

static int g_game;           /* the game's pairs are read: the profile's controller file */
static int g_game_test;      /* test words: the game's path for a moment, nothing written (controls_test_game) */
static char g_player[64];    /* the profile whose controller file is read */
/* Port choice PORT_KEEP_CONTROLLER_SLOTS: the profile's memory of the device of each slot, beside its controller file
   (Controller.ini: Controller.slots), in the port's own UserData (plat_joy_memory). */
static char g_slots_path[PATH_CAP];
/* The game's current name of the PRESETS list (dword_73C28C, written by sub_4C5650): the file chosen last, without its
   folder and extension, 25 characters at most; Load reads <ControllerDir><name>.ini (sub_4C31D0, sub_4A0130). */
static char g_preset_cur[26];

/* The log (main.c's log_line): what the capture, the presets and the profile's controller file do, for the player's
   own tries. */
static void (*g_log)(const char *line);

void controls_set_log(void (*fn)(const char *line)) {
    g_log = fn;
}

static void ctl_log(const char *fmt, ...) {
    char line[640];
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_log(line);
}

/* The element a game code names (spec_pc_entrees 2.3): a slot (JOY1..JOY3), and a half of one of its 8 axes (X..RZ, the
   two sliders), a button (rank 0..31) or a direction of a hat (up, right, down, left). */
enum { EL_NONE, EL_AXIS, EL_BUTTON, EL_HAT };
typedef struct JoyElem {
    unsigned char kind, slot, index, sub; /* index: axis, button rank or hat; sub: the axis half (0 +, 1 -), the hat's way */
} JoyElem;
#define JOY_CODES 193
static JoyElem g_joy_elem[JOY_CODES];
static short g_axis_code[PLAT_JOY_SLOTS][PLAT_JOY_AXES][2];
static short g_button_code[PLAT_JOY_SLOTS][PLAT_JOY_BUTTONS];
static short g_hat_code[PLAT_JOY_SLOTS][PLAT_JOY_HATS][4];

/* The devices as the last reading found them: each slot's description and state, its axes through the game's curve (x)
   and as positions over their range (p), the buttons read, the keyboard's keys with their modes and repeat timers, the
   keys "pressed" this frame. */
typedef struct AxisK {
    float rmin, range, c, h, kp, km, s;
    float scale; /* the steering's axis: the wheel's own rotation over the car's (steering.h), 1 otherwise */
} AxisK;
static PlatJoyInfo g_ji[PLAT_JOY_SLOTS_MAX];
static PlatJoyState g_js[PLAT_JOY_SLOTS_MAX];
static int g_jon[PLAT_JOY_SLOTS_MAX];
static AxisK g_jk[PLAT_JOY_SLOTS_MAX][PLAT_JOY_AXES];
static float g_jx[PLAT_JOY_SLOTS_MAX][PLAT_JOY_AXES];
static float g_jp[PLAT_JOY_SLOTS_MAX][PLAT_JOY_AXES];
static int g_jbuttons[PLAT_JOY_SLOTS_MAX];
/* The slots read: the game's three, or every one with the port choice PORT_ALL_CONTROLLERS (read once a frame, on the
   main thread). */
static int g_slots = PLAT_JOY_SLOTS;
static unsigned char g_kdown[256], g_kwas[256], g_khit[256], g_kmode[256];
/* The keys another reader takes from the commands (controls_mask_keys): asked, and held under the mask. */
static unsigned char g_kmask[256], g_kmask_held[256];
/* The game controllers' elements another reader takes from the commands (controls_mask_joy): asked, held under the
   mask, and each slot's state of rest with its tolerance (kept after the mask goes, for the elements still held). */
static ControlsJoyElems g_jmask[PLAT_JOY_SLOTS_MAX], g_jheld[PLAT_JOY_SLOTS_MAX];
static PlatJoyState g_jrest[PLAT_JOY_SLOTS_MAX];
static int g_jtol[PLAT_JOY_SLOTS_MAX];
static float g_ktimer[256];
static uint64_t g_kprev;

/* Test words: devices given instead of the platform's (controls_test_devices); "nopad": the platform's hidden, three
   empty slots and no key (controls_test_no_devices). */
static int g_tdev, g_nodev;
/* The devices' tables the input thread reads (controls_sample) while the main thread renews them once a frame. */
static ThreadMutex g_dev_mx;
static int g_dev_mx_ok = -1;

static void dev_lock(void) {
    if (g_dev_mx_ok < 0) g_dev_mx_ok = thread_mutex_create(&g_dev_mx, "controls") == 0;
    if (g_dev_mx_ok > 0) thread_mutex_lock(&g_dev_mx);
}

static void dev_unlock(void) {
    if (g_dev_mx_ok > 0) thread_mutex_unlock(&g_dev_mx);
}
static PlatJoyInfo g_tji[PLAT_JOY_SLOTS_MAX];
static PlatJoyState g_tjs[PLAT_JOY_SLOTS_MAX];
static int g_tjon[PLAT_JOY_SLOTS_MAX];
static unsigned char g_tkeys[256];

/* The capture of the game's path: the axes' positions when the wait began, the candidate of the last frame (a
   controller's input in the "overwrite?" question counts when it starts). */
static float g_cap_p0[PLAT_JOY_SLOTS_MAX][PLAT_JOY_AXES];
static unsigned g_cap_held[PLAT_JOY_SLOTS_MAX]; /* buttons held when the wait began: inputs once let go */
static Binding g_cap_prev;
static int g_cap_all_keys0; /* every key in mode 0 while waiting */

static int bit_of(unsigned mask) {
    int n = 0;
    while (mask > 1) {
        mask >>= 1;
        n++;
    }
    return n;
}

/* The read mode of a binding of the game's table (spec_commandes 1.3, sub_4AB1D0). */
static int mode_of_internal(int i, int gear_hold) {
    if (i >= 32 && i <= 39) return gear_hold ? CTL_MODE_HOLD : CTL_MODE_PRESS;
    if (i <= 7 || i == 17 || i == 18 || i == 20 || i == 21 || (i >= 24 && i <= 27) || i == 41 || i == 44 || (i >= 46 && i <= 54) ||
        (i >= 100 && i <= 121) || i == 123)
        return CTL_MODE_HOLD;
    if (i == 11 || (i >= 13 && i <= 16)) return CTL_MODE_REPEAT;
    return CTL_MODE_PRESS;
}

static void set_modes(int gear_hold) {
    int c;
    if (gear_hold == g_gear_hold) return;
    for (c = 0; c < CTL_COUNT; c++) g_mode[c] = (unsigned char)mode_of_internal(k_cmds[c].internal, gear_hold);
    g_gear_hold = gear_hold;
}

static void tables(void) {
    static int ready;
    int c;
    if (ready) return;
    set_modes(1);
    g_row_count = 0;
    for (c = 0; c < CTL_COUNT; c++) {
        if (!(k_cmds[c].flags & CMD_HIDDEN)) g_row_cmd[g_row_count++] = (short)c;
    }
    ready = 1;
}

static int valid(int cmd) {
    return cmd >= 0 && cmd < CTL_COUNT;
}

static void bind_button(int cmd, unsigned mask) {
    g_bind[cmd].device = DEV_PAD;
    g_bind[cmd].code = BUTTON_BASE + bit_of(mask);
}

static void bind_axis(int cmd, int axis) {
    g_bind[cmd].device = DEV_PAD;
    g_bind[cmd].code = axis;
}

static int is_pad(const Binding *b) {
    return b->device == DEV_PAD && ((b->code >= AXIS_FIRST && b->code <= AXIS_LAST) || (b->code >= BUTTON_BASE && b->code < BUTTON_BASE + 32));
}

/* (0, 89) and the port's old (0, 0): no binding. */
static int is_unbound(const Binding *b) {
    return b->device == DEV_NONE && (b->code == UNBOUND_CODE || b->code == 0);
}

static void unbind_all(void) {
    int i;
    for (i = 0; i < CTL_COUNT; i++) {
        g_bind[i].device = DEV_NONE;
        g_bind[i].code = UNBOUND_CODE;
    }
}

/* The port's layout ("PS Vita" of Basic Controls). The d-pad drives the MFD (Pit Menu Up / Down, Dec / Inc; a long
   press on Dec / Inc turns the page, see main.c); the looks and the swingman are on the right stick pushed past half
   way, whose smaller pushes are the free look. Every other command stays unbound (spec_commandes 20.2: no new default
   key; each one is bound on the controls page as in the game). */
static void defaults(void) {
    tables();
    unbind_all();
    g_bind_game = 0;
    bind_button(CTL_ACCELERATE, PLAT_BTN_CROSS);
    bind_button(CTL_BRAKE, PLAT_BTN_SQUARE);
    bind_axis(CTL_STEER_LEFT, 1);
    bind_axis(CTL_STEER_RIGHT, 2);
    bind_button(CTL_SHIFT_UP, PLAT_BTN_RTRIGGER);
    bind_button(CTL_SHIFT_DOWN, PLAT_BTN_LTRIGGER);
    bind_button(CTL_HANDBRAKE, PLAT_BTN_CIRCLE);
    bind_axis(CTL_LOOK_LEFT, 5);
    bind_axis(CTL_LOOK_RIGHT, 6);
    bind_axis(CTL_SWINGMAN_CAMERA, 7);
    bind_axis(CTL_REAR_LOOK, 8);
    bind_button(CTL_DRIVING_CAMERAS, PLAT_BTN_TRIANGLE);
    bind_button(CTL_RESTART_RACE, PLAT_BTN_SELECT);
    bind_button(CTL_PIT_MENU_UP, PLAT_BTN_UP);
    bind_button(CTL_PIT_MENU_DOWN, PLAT_BTN_DOWN);
    bind_button(CTL_PIT_MENU_DEC, PLAT_BTN_LEFT);
    bind_button(CTL_PIT_MENU_INC, PLAT_BTN_RIGHT);
    bind_button(CTL_INSTANT_REPLAY, CTL_FRONT_TOUCH_BIT);
}

/* A file written before the HUD (no "Cycle HUD MFDs" line) still has the d-pad on the looks and the swingman: the
   bindings that are still the old defaults move to the new layout, the others are the player's and stay. */
static void migrate_dpad(void) {
    static const struct { int cmd; unsigned old_button; int axis; unsigned new_button; } moves[] = {
        {CTL_LOOK_LEFT, PLAT_BTN_LEFT, 5, 0}, {CTL_LOOK_RIGHT, PLAT_BTN_RIGHT, 6, 0}, {CTL_REAR_LOOK, PLAT_BTN_DOWN, 8, 0},
        {CTL_SWINGMAN_CAMERA, PLAT_BTN_UP, 7, 0}, {CTL_PIT_MENU_UP, 0, 0, PLAT_BTN_UP}, {CTL_PIT_MENU_DOWN, 0, 0, PLAT_BTN_DOWN},
        {CTL_PIT_MENU_DEC, 0, 0, PLAT_BTN_LEFT}, {CTL_PIT_MENU_INC, 0, 0, PLAT_BTN_RIGHT},
    };
    size_t i;
    for (i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
        Binding *b = &g_bind[moves[i].cmd];
        int was_default = moves[i].old_button ? (b->device == DEV_PAD && b->code == BUTTON_BASE + bit_of(moves[i].old_button))
                                              : is_unbound(b);
        if (!was_default) continue;
        if (moves[i].axis) bind_axis(moves[i].cmd, moves[i].axis);
        else bind_button(moves[i].cmd, moves[i].new_button);
    }
}

/* ---- the game's pairs: codes, names, defaults ---- */

/* The game's interleaved table of the controllers' codes (sub_4A4CD0; spec_pc_entrees 2.3): per slot, the first code
   of the axes X..RZ (+ then - for each), of the two sliders, of buttons 1..16, of button 17, of buttons 18..29, of
   buttons 30..32 and of the four hats (up, right, down, left for each). Codes 1..192, each one element. */
static void joy_codes(void) {
    static const short axis[3] = {1, 30, 110}, slider[3] = {102, 106, 154}, b0[3] = {13, 42, 122}, b16[3] = {29, 161, 177},
                       b17[3] = {58, 162, 178}, b29[3] = {158, 174, 190}, hat[3] = {70, 86, 138};
    static int ready;
    int s, a, h, d, b;
    if (ready) return;
    for (s = 0; s < PLAT_JOY_SLOTS; s++) {
        for (a = 0; a < PLAT_JOY_AXES; a++) {
            for (h = 0; h < 2; h++) {
                int code = a < 6 ? axis[s] + 2 * a + h : slider[s] + 2 * (a - 6) + h;
                JoyElem e = {EL_AXIS, (unsigned char)s, (unsigned char)a, (unsigned char)h};
                g_joy_elem[code] = e;
                g_axis_code[s][a][h] = (short)code;
            }
        }
        for (b = 0; b < PLAT_JOY_BUTTONS; b++) {
            int code = b < 16 ? b0[s] + b : b == 16 ? b16[s] : b < 29 ? b17[s] + b - 17 : b29[s] + b - 29;
            JoyElem e = {EL_BUTTON, (unsigned char)s, (unsigned char)b, 0};
            g_joy_elem[code] = e;
            g_button_code[s][b] = (short)code;
        }
        for (h = 0; h < PLAT_JOY_HATS; h++) {
            for (d = 0; d < 4; d++) {
                int code = hat[s] + 4 * h + d;
                JoyElem e = {EL_HAT, (unsigned char)s, (unsigned char)h, (unsigned char)d};
                g_joy_elem[code] = e;
                g_hat_code[s][h][d] = (short)code;
            }
        }
    }
    ready = 1;
}

static const JoyElem *joy_elem(int code) {
    joy_codes();
    return code > 0 && code < JOY_CODES && g_joy_elem[code].kind != EL_NONE ? &g_joy_elem[code] : 0;
}

/* The element of a pair: type 1, the game's table; type 2 (PORT_ALL_CONTROLLERS), JOYn's element whose JOY1 code is
   the pair's code past its thousands. 0 for anything else, and for type 2 while the choice is off (the game's: bound to
   nothing). */
static int pair_elem(int type, int code, JoyElem *out) {
    const JoyElem *e;
    if (type == TYPE_JOY) {
        if (!(e = joy_elem(code))) return 0;
        *out = *e;
        return 1;
    }
    if (type == TYPE_JOY_MORE && g_slots > PLAT_JOY_SLOTS && code > 0) {
        int n = code / JOY_MORE_STEP;
        if (n <= PLAT_JOY_SLOTS || n > g_slots || !(e = joy_elem(code % JOY_MORE_STEP)) || e->slot != 0) return 0;
        *out = *e;
        out->slot = (unsigned char)(n - 1);
        return 1;
    }
    return 0;
}

static int bind_elem(const Binding *b, JoyElem *out) {
    return pair_elem(b->device, b->code, out);
}

/* The pair of slot s's element: the game's code for its three, the port's type 2 past them. */
static Binding slot_pair(int s, const short *codes_of_slot0, const short *codes_of_slot) {
    Binding b;
    if (s < PLAT_JOY_SLOTS) {
        b.device = TYPE_JOY;
        b.code = *codes_of_slot;
    } else {
        b.device = TYPE_JOY_MORE;
        b.code = (s + 1) * JOY_MORE_STEP + *codes_of_slot0;
    }
    return b;
}

static Binding axis_pair(int s, int a, int h) {
    joy_codes();
    return slot_pair(s, &g_axis_code[0][a][h], s < PLAT_JOY_SLOTS ? &g_axis_code[s][a][h] : 0);
}

static Binding button_pair(int s, int b) {
    joy_codes();
    return slot_pair(s, &g_button_code[0][b], s < PLAT_JOY_SLOTS ? &g_button_code[s][b] : 0);
}

static Binding hat_pair(int s, int h, int d) {
    joy_codes();
    return slot_pair(s, &g_hat_code[0][h][d], s < PLAT_JOY_SLOTS ? &g_hat_code[s][h][d] : 0);
}

/* The name the game shows for a controller code (its table of 9-character names, sub_4A6EB0): "JOY1 X+", "JOY1 RZ-",
   "JOY1 S0+", "JOY1 B18", "JOY1 P0U" / "P0R" / "P0D" / "P0L"; 0 is "-EMPTY-". The game's table writes JOY2 for codes
   182 and 188, buttons 22 and 28 of the third controller: kept. "" past the table. */
static void elem_name(const JoyElem *e, int joy, char *out, size_t cap) {
    static const char *const axes[PLAT_JOY_AXES] = {"X", "Y", "Z", "RX", "RY", "RZ", "S0", "S1"};
    static const char dirs[4] = {'U', 'R', 'D', 'L'};
    if (e->kind == EL_AXIS) snprintf(out, cap, "JOY%d %s%c", joy, axes[e->index], e->sub ? '-' : '+');
    else if (e->kind == EL_BUTTON) snprintf(out, cap, "JOY%d B%d", joy, e->index + 1);
    else snprintf(out, cap, "JOY%d P%d%c", joy, e->index, dirs[e->sub]);
}

static void joy_code_name(int code, char *out, size_t cap) {
    const JoyElem *e;
    int joy;
    if (code == 0) {
        str_copy(out, cap, "-EMPTY-");
        return;
    }
    e = joy_elem(code);
    if (!e) {
        out[0] = 0;
        return;
    }
    joy = code == 182 || code == 188 ? 2 : e->slot + 1;
    elem_name(e, joy, out, cap);
}

/* A type 2 pair's name (PORT_ALL_CONTROLLERS): the game's shape, "JOY4 B1"; "" when the pair names nothing. */
static void more_code_name(int code, char *out, size_t cap) {
    JoyElem e;
    if (!pair_elem(TYPE_JOY_MORE, code, &e)) {
        out[0] = 0;
        return;
    }
    elem_name(&e, e.slot + 1, out, cap);
}

/* The keys' names the game shows (its two tables of 16-character names, DIK codes 0..89 and 128..215, QWERTY names);
   no name for 89 (the unbound code) and outside the tables: such a key cannot be captured. The second table's
   entries 185 to 198 repeat names of the first one (DIK 197, Pause, shows "NUM_LK"), and the Windows keys sit at 212
   to 214: the game's, kept. */
static const char *const k_key_lo[90] = {
    "PAUSE", "ESC", "NUM_1", "NUM_2", "NUM_3", "NUM_4", "NUM_5", "NUM_6", "NUM_7", "NUM_8", "NUM_9", "NUM_0", "MINUS", "EQUAL",
    "BACKSP", "TAB", "Q_KEY", "W_KEY", "E_KEY", "R_KEY", "T_KEY", "Y_KEY", "U_KEY", "I_KEY", "O_KEY", "P_KEY", "LF_BRKT",
    "RT_BRKT", "ENTER", "CTRL", "A_KEY", "S_KEY", "D_KEY", "F_KEY", "G_KEY", "H_KEY", "J_KEY", "K_KEY", "L_KEY", "SEMI",
    "SNGL_QT", "TILDE", "LF_SHFT", "BK_SLSH", "Z_KEY", "X_KEY", "C_KEY", "V_KEY", "B_KEY", "N_KEY", "M_KEY", "COMMA", "PERIOD",
    "FR_SLSH", "RT_SHFT", "KP_STAR", "ALT", "SPACE", "CAPS", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10",
    "NUM_LK", "SCR_LK", "KP 7", "KP 8", "KP 9", "KP MNUS", "KP 4", "KP 5", "KP 6", "KP PLUS", "KP 1", "KP 2", "KP 3", "KP 0",
    "KP DOT", "-EMPTY-", "-EMPTY-", "OEM_102", "F11", "F12", "-EMPTY-",
};
static const char *const k_key_hi[88] = {
    [28] = "KP ENT", [29] = "RT_CTRL", [53] = "KP SLSH", [55] = "PRT_SCR", [56] = "RT ALT", [57] = "SPACE", [58] = "CAPS",
    [59] = "F1", [60] = "F2", [61] = "F3", [62] = "F4", [63] = "F5", [64] = "F6", [65] = "F7", [66] = "F8", [67] = "F9",
    [68] = "F10", [69] = "NUM_LK", [70] = "SCR_LK", [71] = "HOME", [72] = "UP_ARR", [73] = "PG_UP", [75] = "LF_ARR",
    [77] = "RT_ARR", [79] = "END", [80] = "DN_ARR", [81] = "PG_DN", [82] = "INSERT", [83] = "DELETE", [84] = "LF WIN",
    [85] = "RT_WIN", [86] = "APPS",
};

static const char *key_name(int code) {
    if (code == UNBOUND_CODE) return 0;
    if (code >= 0 && code < 90) return k_key_lo[code];
    if (code >= 128 && code < 216) return k_key_hi[code - 128] ? k_key_hi[code - 128] : "-EMPTY-";
    return 0;
}

/* The DIK codes the capture refuses ("Reserved Key"): Caps Lock, Num Lock, Scroll Lock, Print Screen, Pause. Escape
   ends the wait (unbinding); Enter answers the question of a binding in use. */
enum { DIK_ESCAPE = 1, DIK_RETURN = 28 };
static int key_reserved(int code) {
    return code == 58 || code == 69 || code == 70 || code == 183 || code == 197;
}

/* The game's registration defaults of the bindings (sub_4A0310; spec_commandes 1.5); every other command (0, 89). A
   profile's controller file is read over Basic Controls 1 or 2 instead (game_load_base); Basic Controls 1 takes the
   pedals, steering and paddles from here. */
static const struct { short cmd, code; } k_game_defaults[] = {
    {CTL_ACCELERATE, 30}, {CTL_BRAKE, 44}, {CTL_STEER_LEFT, 51}, {CTL_STEER_RIGHT, 52}, {CTL_SHIFT_UP, 56},
    {CTL_SHIFT_DOWN, 184}, {CTL_CLUTCH, 16}, {CTL_TOGGLE_AI, 23}, {CTL_DRIVER_HOT_SWAP, 17}, {CTL_PASSENGER_SELECT, 25},
    {CTL_DISPLAY_MODE, 28}, {CTL_PIT_REQUEST, 31}, {CTL_PIT_MENU_UP, 200}, {CTL_PIT_MENU_DOWN, 208},
    {CTL_PIT_MENU_INC, 205}, {CTL_PIT_MENU_DEC, 203}, {CTL_TC_OVERRIDE, 24}, {CTL_LAUNCH_CONTROL, 53},
    {CTL_SPEED_LIMITER, 38}, {CTL_BIAS_FORWARD, 26}, {CTL_BIAS_REARWARD, 27}, {CTL_LOOK_LEFT, 47}, {CTL_LOOK_RIGHT, 49},
    {CTL_REAR_LOOK, 48}, {CTL_INSTANT_REPLAY, 19}, {CTL_PAUSE, 25}, {CTL_TOGGLE_FREE_MOVE, 22}, {CTL_VEHICLE_LABELS, 15},
    {CTL_HW_PLUGINS, 34},
};

/* The keyboard preset that Basic Controls 1, 2 and 3 give every command but the pedals, steering and paddles
   (sub_4A1FD0; spec_commandes 1.5): the rest unbound. The 11 aids take F1 to F10, then F11. */
static const struct { short cmd, code; } k_key_preset[] = {
    {CTL_CLUTCH, 16}, {CTL_REAR_LOOK, 48}, {CTL_LOOK_LEFT, 47}, {CTL_LOOK_RIGHT, 49}, {CTL_BIAS_FORWARD, 26},
    {CTL_BIAS_REARWARD, 27}, {CTL_SPEED_LIMITER, 38}, {CTL_INSTANT_REPLAY, 19}, {CTL_DISPLAY_MODE, 28}, {CTL_PIT_REQUEST, 31},
    {CTL_PIT_MENU_UP, 200}, {CTL_PIT_MENU_DOWN, 208}, {CTL_PIT_MENU_INC, 205}, {CTL_PIT_MENU_DEC, 203},
    {CTL_TOGGLE_FREE_MOVE, 22}, {CTL_PAUSE, 25}, {CTL_TC_OVERRIDE, 24}, {CTL_LAUNCH_CONTROL, 53}, {CTL_HEADLIGHTS, 35},
    {CTL_REALTIME_CHAT, 20}, {CTL_QUICK_CHAT_10, 2}, {CTL_QUICK_CHAT_11, 11}, {CTL_QUICK_CHAT_12, 3}, {CTL_TOGGLE_MIRROR, 4},
    {CTL_TOGGLE_STATS, 5}, {CTL_TOGGLE_TACH, 6}, {CTL_CYCLE_MFD, 7}, {CTL_TOGGLE_OVERLAYS, 8}, {CTL_SCREENSHOT, 88},
    {CTL_STEERING_HELP, 59}, {CTL_OPPOSITE_LOCK, 60}, {CTL_BRAKING_HELP, 61}, {CTL_STABILITY_CONTROL, 62},
    {CTL_SPIN_RECOVERY, 63}, {CTL_INVULNERABILITY, 64}, {CTL_AUTO_SHIFTING, 65}, {CTL_TRACTION_CONTROL, 66},
    {CTL_ANTILOCK_BRAKES, 67}, {CTL_AUTO_PIT_LANE, 68}, {CTL_AUTO_CLUTCH, 87}, {CTL_VIEW_NEXT, 78}, {CTL_VIEW_PREVIOUS, 74},
    {CTL_VIEW_ORIGINAL, 156}, {CTL_DRIVING_CAMERAS, 210}, {CTL_ONBOARD_CAMERAS, 199}, {CTL_SWINGMAN_CAMERA, 201},
    {CTL_SPECTATOR_CAMERAS, 207}, {CTL_TRACKING_CAMERAS, 209}, {CTL_SWINGMAN_UP, 72}, {CTL_SWINGMAN_DOWN, 80},
    {CTL_SWINGMAN_LEFT, 75}, {CTL_SWINGMAN_RIGHT, 77}, {CTL_SWINGMAN_ZOOM_IN, 73}, {CTL_SWINGMAN_ZOOM_OUT, 71},
    {CTL_SWINGMAN_RESET, 76}, {CTL_HW_PLUGINS, 34},
};

static void bind_pair(int cmd, int type, int code) {
    g_bind[cmd].device = type;
    g_bind[cmd].code = code;
}

/* The 30 commands Basic Controls 1, 2 and 3 unbind (sub_4A1FD0): the free camera's, the boost, Zero Free Move, Restart
   Race, the voice chat, Push To change camera view, Reset Force Feedback and the seven displays. The 41 others it does
   not name (the gears, Neutral, the seat, the looks up, down and rolled, Handbrake, Ignition, Starter, Horn, the first
   nine Quick Chats, the External Signals, Toggle AI Control, Driver Hot Swap, Passenger Select, Vehicle Labels, Time
   Acceleration) keep the binding they had. */
static const short k_key_preset_unbound[] = {
    CTL_CAM_SLOW_MOVE, CTL_CAM_MOVE_FORWARD, CTL_CAM_MOVE_BACKWARD, CTL_CAM_MOVE_LEFT, CTL_CAM_MOVE_RIGHT, CTL_CAM_MOVE_UP,
    CTL_CAM_MOVE_DOWN, CTL_CAM_TILT_UP, CTL_CAM_TILT_DOWN, CTL_CAM_TILT_LEFT, CTL_CAM_TILT_RIGHT, CTL_CAM_TURN_LEFT,
    CTL_CAM_TURN_RIGHT, CTL_CAM_ZOOM_IN, CTL_CAM_ZOOM_OUT, CTL_INCREMENT_BOOST, CTL_DECREMENT_BOOST, CTL_TEMPORARY_BOOST,
    CTL_ZERO_FREE_MOVE, CTL_RESTART_RACE, CTL_PUSH_TO_TALK, CTL_CAMERA_CHANGE, CTL_RESET_FFB, CTL_STANDARD_DISPLAY,
    CTL_PIT_DISPLAY, CTL_VEHICLE_STATUS, CTL_DRIVING_AIDS, CTL_EXTRA_INFO, CTL_RACE_INFO, CTL_STANDINGS_DISPLAY,
};

/* The game's registry as it starts (sub_4A0310): its registration defaults, every other command (0, 89). The game's
   path holds it until a profile's file is read; the bindings then carry over from one profile to the next for what a
   file and Basic Controls do not name, as in the game. */
static void game_registration(void) {
    size_t i;
    unbind_all();
    for (i = 0; i < sizeof(k_game_defaults) / sizeof(k_game_defaults[0]); i++) bind_pair(k_game_defaults[i].cmd, TYPE_KEY, k_game_defaults[i].code);
    g_bind_game = 1;
}

/* Basic Controls 1, 2, 3 without a file (sub_4A1FD0; spec_pc_entrees 2.7): the keyboard preset (k_key_preset, and the
   30 commands it unbinds), then the pedals, the steering and the paddles: on the keyboard as the registration defaults
   (1), or the axes X and Y and buttons 11 and 12 of the first (2) or the second (3) controller. The other 41 commands
   are left as they are. */
static void game_basic_preset(int value) {
    size_t i;
    if (!g_bind_game) game_registration();
    for (i = 0; i < sizeof(k_key_preset) / sizeof(k_key_preset[0]); i++) bind_pair(k_key_preset[i].cmd, TYPE_KEY, k_key_preset[i].code);
    for (i = 0; i < sizeof(k_key_preset_unbound) / sizeof(k_key_preset_unbound[0]); i++) bind_pair(k_key_preset_unbound[i], TYPE_KEY, UNBOUND_CODE);
    if (value == 2 || value == 3) {
        int s = value - 2;
        joy_codes();
        bind_pair(CTL_STEER_RIGHT, TYPE_JOY, g_axis_code[s][PLAT_AXIS_X][0]);
        bind_pair(CTL_STEER_LEFT, TYPE_JOY, g_axis_code[s][PLAT_AXIS_X][1]);
        bind_pair(CTL_ACCELERATE, TYPE_JOY, g_axis_code[s][PLAT_AXIS_Y][1]);
        bind_pair(CTL_BRAKE, TYPE_JOY, g_axis_code[s][PLAT_AXIS_Y][0]);
        bind_pair(CTL_SHIFT_UP, TYPE_JOY, g_button_code[s][10]);
        bind_pair(CTL_SHIFT_DOWN, TYPE_JOY, g_button_code[s][11]);
    } else {
        for (i = 0; i < 6; i++) bind_pair(k_game_defaults[i].cmd, TYPE_KEY, k_game_defaults[i].code);
    }
}

/* ---- the game's pairs: the devices, read once a frame ---- */

/* The modes of the keys (spec_pc_entrees 4.1, spec_commandes 1.3): the fixed keys the game sets first (sub_4A6B70:
   both Ctrl, left Alt, both Shift, [ ], the keypad's 1..9, * and /, Backspace and the arrows held; - and = repeated;
   the rest a single press), then each binding of a key gives its key the mode of its command, in the order of the
   game's table. While the controls page waits for an input, every key is a single press. */
static short g_by_internal[CTL_COUNT];

static void key_modes(void) {
    static const unsigned char hold[] = {29, 157, 56, 42, 54, 26, 27, 79, 80, 81, 75, 76, 77, 71, 72, 73, 55, 181, 14, 200, 208, 203, 205};
    static int ready;
    size_t i;
    int k;
    if (!ready) {
        for (k = 0; k < CTL_COUNT; k++) g_by_internal[k_cmds[k].internal] = (short)k;
        ready = 1;
    }
    memset(g_kmode, CTL_MODE_PRESS, sizeof(g_kmode));
    if (g_cap_all_keys0) return;
    for (i = 0; i < sizeof(hold); i++) g_kmode[hold[i]] = CTL_MODE_HOLD;
    g_kmode[12] = g_kmode[13] = CTL_MODE_REPEAT;
    for (k = 0; k < CTL_COUNT; k++) {
        const Binding *b = &g_bind[g_by_internal[k]];
        if (b->device == TYPE_KEY && b->code > 0 && b->code < 256 && b->code != UNBOUND_CODE) g_kmode[b->code] = g_mode[g_by_internal[k]];
    }
}

/* The game's axis curve (spec_reglages B.2; sub_4A5DF0, sub_4A5F70) on a raw value: c the centre, h the half dead
   zone, k+ and k- the slopes, s = 2 Sensitivity; g(y) = s y + (1 - s) y^2. */
static float curve_of(const AxisK *k, float r) {
    float y;
    if (r >= k->c) {
        if (r - k->h < k->c) return 0;
        y = fminf(1.0f, (r - k->h - k->c) * k->kp * k->scale);
        return k->s * y + (1.0f - k->s) * y * y;
    }
    if (r + k->h > k->c) return 0;
    y = fminf(1.0f, (k->c - r - k->h) * k->km * k->scale);
    return -(k->s * y + (1.0f - k->s) * y * y);
}

/* The same past the full command (a steering's axis scaled to the car's rotation: the wheel past the car's lock, for
   the force feedback's soft stop): 1 plus the travel beyond, in commands. */
static float curve_ext(const AxisK *k, float r) {
    float y;
    if (r >= k->c) {
        if (r - k->h < k->c) return 0;
        y = (r - k->h - k->c) * k->kp * k->scale;
        return y <= 1.0f ? k->s * y + (1.0f - k->s) * y * y : y;
    }
    if (r + k->h > k->c) return 0;
    y = (k->c - r - k->h) * k->km * k->scale;
    return -(y <= 1.0f ? k->s * y + (1.0f - k->s) * y * y : y);
}

/* The constants of axis a of slot s (spec_reglages B.2.1, spec_pc_entrees 3.1): the device's range, the controller
   file's Axis [s, a] Center, Dead Zone (both held to 0..1) and Sensitivity (>= 0). */
static void axis_consts(int s, int a, const PlatJoyInfo *ji, AxisK *k) {
    char key[40];
    float lo = (float)ji->range_min[a], hi = (float)ji->range_max[a], R = hi - lo, C, Z, S, d;
    snprintf(key, sizeof(key), "Axis [%02d, %02d] Center", s, a);
    C = fmaxf(0.0f, fminf(1.0f, settings_value(key, 0.5f)));
    snprintf(key, sizeof(key), "Axis [%02d, %02d] Dead Zone", s, a);
    Z = fmaxf(0.0f, fminf(1.0f, settings_value(key, 0.0f)));
    snprintf(key, sizeof(key), "Axis [%02d, %02d] Sensitivity", s, a);
    S = fmaxf(0.0f, settings_value(key, 0.5f));
    k->rmin = lo;
    k->range = R;
    k->c = lo + C * R;
    k->h = 0.5f * Z * R;
    d = hi - k->h - k->c;
    k->kp = d != 0 ? 1.0f / d : 0;
    d = k->c - lo - k->h;
    k->km = d != 0 ? 1.0f / d : 0;
    k->s = 2.0f * S;
    k->scale = 1.0f;
}

static int dev_info(int s, PlatJoyInfo *out) {
    if (g_tdev) {
        if (g_tjon[s]) *out = g_tji[s];
        return g_tjon[s];
    }
    if (g_nodev) return 0;
    return plat_joy_info(s, out);
}

/* The directions of a hat's angle (bit k: 9000 k hundredths of a degree, or one of its two diagonals); 0 centred. */
static unsigned hat_dirs(int h) {
    unsigned d = 0;
    int k;
    if (h < 0 || h >= 36000) return 0;
    for (k = 0; k < 4; k++) {
        int off = ((h - 9000 * k) % 36000 + 36000) % 36000;
        if (off <= 4500 || off >= 31500) d |= 1u << k;
    }
    return d;
}

/* Slot s's elements taken from the commands (controls_mask_joy) in its state st: asked or still held, they read at
   rest. update (the frame's reading, on the main thread): an element asked and away from its rest is held, one back at
   rest no longer is. Under the devices' lock. */
static void joy_take(int s, PlatJoyState *st, int update) {
    const ControlsJoyElems *m = &g_jmask[s];
    ControlsJoyElems *h = &g_jheld[s];
    const PlatJoyState *r = &g_jrest[s];
    unsigned dirs;
    int a;
    if (!(m->axes | m->buttons | m->hat0 | h->axes | h->buttons | h->hat0)) return;
    for (a = 0; a < PLAT_JOY_AXES; a++) {
        unsigned bit = 1u << a;
        if (update) {
            int away = abs(st->axis[a] - r->axis[a]) > g_jtol[s];
            if ((m->axes & bit) && away) h->axes |= bit;
            else if (!away) h->axes &= ~bit;
        }
        if ((m->axes | h->axes) & bit) st->axis[a] = r->axis[a];
    }
    if (update) h->buttons = (h->buttons | (m->buttons & st->buttons)) & st->buttons;
    st->buttons &= ~(m->buttons | h->buttons);
    dirs = hat_dirs(st->hat[0]);
    if (update) h->hat0 = (h->hat0 | (m->hat0 & dirs)) & dirs;
    if (dirs & (m->hat0 | h->hat0)) st->hat[0] = PLAT_HAT_CENTRED;
}

static void dev_state(int s, PlatJoyState *out) {
    int h;
    if (g_tdev || g_nodev) {
        if (g_tdev && g_tjon[s]) {
            *out = g_tjs[s];
            return;
        }
        memset(out, 0, sizeof(*out));
        for (h = 0; h < PLAT_JOY_HATS; h++) out->hat[h] = PLAT_HAT_CENTRED;
        return;
    }
    plat_joy_state(s, out);
}

/* The bindings the game reads a profile's controller file over (sub_4A3350, when the file's path is not the one read
   last: spec_pc_entrees 14.1): Basic Controls 2 (the first controller's preset) when a first controller is plugged in,
   else 1 (the keyboard's); the file's lines then replace theirs. A file that lacks a command, or no file at all, leaves
   it there. */
static void game_load_base(void) {
    PlatJoyInfo ji;
    tables();
    game_basic_preset(dev_info(0, &ji) ? 2 : 1);
}

/* Reads the three slots and the keyboard (sub_4A80B0): an empty slot reads nothing (half-axes 0, nothing pressed); a
   device's axes go through the curve, a raw 0 (an axis the device lacks) reading -1 (spec_pc_entrees 3.1); buttons
   up to min(32, max(declared, Minimum Controller Buttons)) (2.5). The keys with the frame's real time dt (4.1): down
   for the first time "pressed" and the timer at -0.5 s; held, a single press is no longer pressed, a repeated one is
   pressed when its timer reaches 0 and the timer goes back to -0.1 s, a held one stays pressed. */
/* The steering's axis (Steer Left or Steer Right bound to a half of it): the car's rotation scales it (steering.h). */
static int steer_axis(int s, int a) {
    static const int cmds[2] = {CTL_STEER_LEFT, CTL_STEER_RIGHT};
    int i;
    for (i = 0; i < 2; i++) {
        JoyElem e;
        if (bind_elem(&g_bind[cmds[i]], &e) && e.kind == EL_AXIS && e.slot == s && e.index == a) return 1;
    }
    return 0;
}

static void game_devices(float dt) {
    int s, a, k, minb = (int)settings_value("Minimum Controller Buttons", 2.0f);
    float steer_scale = steering_scale();
    if (minb < 0) minb = 0;
    if (minb > 32) minb = 32;
    dev_lock();
    g_slots = port_on(PORT_ALL_CONTROLLERS) ? PLAT_JOY_SLOTS_MAX : PLAT_JOY_SLOTS;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        if (s >= g_slots) {
            g_jon[s] = 0;
            continue;
        }
        g_jon[s] = dev_info(s, &g_ji[s]);
        dev_state(s, &g_js[s]);
        joy_take(s, &g_js[s], 1);
        if (!g_jon[s]) {
            memset(g_jx[s], 0, sizeof(g_jx[s]));
            memset(g_jp[s], 0, sizeof(g_jp[s]));
            g_jbuttons[s] = 0;
            continue;
        }
        g_jbuttons[s] = g_ji[s].buttons > minb ? g_ji[s].buttons : minb;
        if (g_jbuttons[s] > PLAT_JOY_BUTTONS) g_jbuttons[s] = PLAT_JOY_BUTTONS;
        for (a = 0; a < PLAT_JOY_AXES; a++) {
            AxisK *kk = &g_jk[s][a];
            float r = (float)g_js[s].axis[a];
            axis_consts(s, a, &g_ji[s], kk);
            if (steer_axis(s, a)) kk->scale = steer_scale;
            g_jx[s][a] = g_js[s].axis[a] == 0 ? -1.0f : curve_of(kk, r);
            g_jp[s][a] = kk->range != 0 ? (r - kk->rmin) / kk->range : 0;
        }
    }
    key_modes();
    if (g_tdev) memcpy(g_kdown, g_tkeys, sizeof(g_kdown));
    else if (g_nodev) memset(g_kdown, 0, sizeof(g_kdown));
    else plat_keys(g_kdown);
    for (k = 1; k < 256; k++) {
        /* A key taken (controls_mask_keys) reads as up, and stays so until it is let go. */
        if (g_kmask[k] && g_kdown[k]) g_kmask_held[k] = 1;
        else if (!g_kdown[k]) g_kmask_held[k] = 0;
        if (g_kmask_held[k]) g_kdown[k] = 0;
    }
    dev_unlock();
    for (k = 1; k < 256; k++) {
        int hit = 0;
        if (g_kdown[k]) {
            if (!g_kwas[k]) {
                hit = 1;
                g_ktimer[k] = -0.5f;
            } else if (g_kmode[k] == CTL_MODE_HOLD) {
                hit = 1;
            } else if (g_kmode[k] == CTL_MODE_REPEAT) {
                g_ktimer[k] += dt;
                if (g_ktimer[k] >= 0) {
                    hit = 1;
                    g_ktimer[k] = -0.1f;
                }
            }
        }
        g_khit[k] = (unsigned char)hit;
        g_kwas[k] = g_kdown[k];
    }
}

/* The frame's real time for the keyboard's repeat. */
static float key_dt(void) {
    uint64_t now = thread_now_us();
    float dt = g_kprev ? (float)(now - g_kprev) / 1e6f : 0;
    g_kprev = now;
    return dt > 1.0f ? 1.0f : dt;
}

/* A controller element as the last reading found it: 1 down (a hat's direction exactly 0, 9000, 18000 or 27000
   hundredths of a degree, never a diagonal; hats 1..3 only on a device that declares them), or the axis half's value. */
static float elem_value(const JoyElem *e, int *axis) {
    int s = e->slot;
    *axis = 0;
    if (!g_jon[s]) return 0;
    if (e->kind == EL_AXIS) {
        float x = g_jx[s][e->index];
        *axis = 1;
        return e->sub ? (x < 0 ? -x : 0) : (x > 0 ? x : 0);
    }
    if (e->kind == EL_BUTTON) return e->index < g_jbuttons[s] && ((g_js[s].buttons >> e->index) & 1u) ? 1.0f : 0;
    if (e->kind == EL_HAT) {
        if (e->index > 0 && e->index >= g_ji[s].hats) return 0;
        return g_js[s].hat[e->index] == 9000 * e->sub ? 1.0f : 0;
    }
    return 0;
}

/* Every command read as the game reads its binding (spec_pc_entrees 2.6): a key "pressed" by its key's mode, a button
   or a hat direction by the command's mode (held, or the first read only), a half-axis past 0.5 at every read. */
static void read_game(ControlState *out) {
    int c;
    game_devices(key_dt());
    for (c = 0; c < CTL_COUNT; c++) {
        const Binding *b = &g_bind[c];
        JoyElem e;
        float v = 0;
        int axis = 0, key = -1, down;
        if (b->device == TYPE_KEY && b->code > 0 && b->code < 256 && b->code != UNBOUND_CODE) {
            key = b->code;
            v = g_kdown[key] ? 1.0f : 0;
        } else if (bind_elem(b, &e)) {
            v = elem_value(&e, &axis);
        }
        if (g_test[c] > v) {
            v = g_test[c];
            key = -1;
        }
        down = v > 0.5f;
        out->value[c] = v;
        out->edge[c] = (unsigned char)(down && !g_was_down[c]);
        out->pressed[c] = (unsigned char)(axis ? down : key >= 0 ? g_khit[key] : g_mode[c] == CTL_MODE_HOLD ? down : out->edge[c]);
        g_was_down[c] = (unsigned char)down;
    }
}

/* The input thread's sample of some commands (sub_4AB950 -> sub_4A6760; spec_pc_entrees 16): the three controllers read
   now (plat_joy_sample, else the frame's reading), each command's value and its raw "down" byte: a key as the last
   reading of the keyboard found it (the thread reads no keyboard), a button or a hat direction down, a half-axis past
   0.5; no mode, no edge (the thread's elements keep their raw state, sub_4A7CE0). The game's path only; the test
   word's holds count. Any thread. */
void controls_sample(const int *cmds, int n, float *value, unsigned char *down) {
    PlatJoyState st[PLAT_JOY_SLOTS_MAX];
    float x[PLAT_JOY_SLOTS_MAX][PLAT_JOY_AXES];
    int s, a, i;
    dev_lock();
    for (s = 0; s < g_slots; s++) {
        if (!g_jon[s]) continue;
        if (g_tdev || g_nodev || !plat_joy_sample(s, &st[s])) st[s] = g_js[s];
        joy_take(s, &st[s], 0);
        for (a = 0; a < PLAT_JOY_AXES; a++) x[s][a] = st[s].axis[a] == 0 ? -1.0f : curve_of(&g_jk[s][a], (float)st[s].axis[a]);
    }
    for (i = 0; i < n; i++) {
        int c = cmds[i];
        const Binding *b;
        JoyElem el, *e = &el;
        float v = 0;
        if (!valid(c)) {
            value[i] = 0;
            down[i] = 0;
            continue;
        }
        b = &g_bind[c];
        if (g_game && b->device == TYPE_KEY && b->code > 0 && b->code < 256 && b->code != UNBOUND_CODE) {
            v = g_kdown[b->code] ? 1.0f : 0;
        } else if (g_game && bind_elem(b, e) && g_jon[e->slot]) {
            s = e->slot;
            if (e->kind == EL_AXIS) {
                float xv = x[s][e->index];
                v = e->sub ? (xv < 0 ? -xv : 0) : (xv > 0 ? xv : 0);
            } else if (e->kind == EL_BUTTON) {
                v = e->index < g_jbuttons[s] && ((st[s].buttons >> e->index) & 1u) ? 1.0f : 0;
            } else if (e->kind == EL_HAT) {
                v = (e->index == 0 || e->index < g_ji[s].hats) && st[s].hat[e->index] == 9000 * e->sub ? 1.0f : 0;
            }
        }
#ifdef __ANDROID__
        /* Proportional touch steering: if steer is keyboard-bound (default), also read
           the virtual joystick X axis so slight wheel movement = slight steering. */
        if (g_game && (c == CTL_STEER_LEFT || c == CTL_STEER_RIGHT) && g_jon[0]) {
            float ax = x[0][PLAT_AXIS_X];
            float av = (c == CTL_STEER_LEFT) ? (ax < 0 ? -ax : 0) : (ax > 0 ? ax : 0);
            if (av > v) v = av;
        }
#endif
        if (g_test[c] > v) v = g_test[c];
        value[i] = v;
        down[i] = (unsigned char)(v > 0.5f);
    }
    dev_unlock();
}

/* The force feedback thread's reading of the steering (ffb.c, the port's model): Steer Right's value less Steer Left's,
   their controllers read now (plat_joy_sample: only the slots of their bindings), as controls_sample reads them. 1 when
   either is a half of a controller's axis; 0 otherwise (a key, a button, the Vita, the test's devices). Any thread. */
int controls_sample_steer(float *u, float *u_ext) {
    static const int cmds[2] = {CTL_STEER_LEFT, CTL_STEER_RIGHT};
    PlatJoyState st;
    float v[2] = {0, 0}, x[2] = {0, 0};
    int i, any = 0, read = -1;
    *u = 0;
    *u_ext = 0;
    if (!g_game || g_tdev || g_nodev || !plat_joy_can_sample()) return 0;
    memset(&st, 0, sizeof(st));
    dev_lock();
    for (i = 0; i < 2; i++) {
        JoyElem e;
        float xv;
        if (!bind_elem(&g_bind[cmds[i]], &e) || e.kind != EL_AXIS || e.slot >= g_slots || !g_jon[e.slot]) continue;
        if (read != e.slot) {
            if (!plat_joy_sample(e.slot, &st)) st = g_js[e.slot];
            joy_take(e.slot, &st, 0);
            read = e.slot;
        }
        xv = st.axis[e.index] == 0 ? -1.0f : curve_of(&g_jk[e.slot][e.index], (float)st.axis[e.index]);
        v[i] = e.sub ? (xv < 0 ? -xv : 0) : (xv > 0 ? xv : 0);
        xv = st.axis[e.index] == 0 ? -g_jk[e.slot][e.index].scale : curve_ext(&g_jk[e.slot][e.index], (float)st.axis[e.index]);
        x[i] = e.sub ? (xv < 0 ? -xv : 0) : (xv > 0 ? xv : 0);
        if (g_test[cmds[i]] > v[i]) v[i] = x[i] = g_test[cmds[i]];
        any = 1;
    }
    dev_unlock();
    *u = v[1] - v[0];
    *u_ext = x[1] - x[0];
    return any;
}

/* The "Control - <name>="(d, c)"" lines of a controller file over the port's defaults (a command the file lacks keeps
   its default, as the game registers one for each). Every command is read, the aids and the network's included, and
   its pair is kept as written, whatever the device: written back, the file is the same. Returns 0 when the file cannot
   be read; *hud is 0 for a file written before the HUD commands. */
/* How many pairs the last read_bindings took from its file (the log of a profile's controller file). */
static int g_read_pairs;

static int read_bindings(const char *path, int *hud) {
    uint8_t *text = 0;
    size_t size = 0;
    int i;
    size_t k;
    g_read_pairs = 0;
    if (!read_file(path, &text, &size)) return 0;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    /* The first files of the game (gMa1.000f, 2005: AZ Keyboard.ini, the older wheels) have zero bytes in their header
       line: they read as blanks. */
    for (k = 0; k < size; k++) {
        if (!text[k]) text[k] = ' ';
    }
    if (g_game) game_load_base();
    else defaults();
    for (i = 0; i < CTL_COUNT; i++) {
        char key[80];
        const char *p;
        int dev, code;
        snprintf(key, sizeof(key), "Control - %s=\"(", k_cmds[i].key);
        p = strstr((const char *)text, key);
        if (p && sscanf(p + strlen(key), "%d, %d", &dev, &code) == 2) {
            g_bind[i].device = dev;
            g_bind[i].code = code;
            g_read_pairs++;
        }
    }
    if (hud) *hud = strstr((const char *)text, "Control - Cycle HUD MFDs=") != 0;
    free(text);
    return 1;
}

/* The port's controller file: the [ Input ] section of the game's controller files, the 133 commands in the file's
   order (spec_commandes 1.1), each with its pair (the Vita pad's codes, (0, 89) unbound, or what the file had). */
static int write_bindings(const char *path) {
    size_t cap = 64 + (size_t)CTL_COUNT * 80, n = 0;
    char *out = xmalloc(cap), dir[PATH_CAP];
    int i, ok;
    n += (size_t)snprintf(out + n, cap - n, "[CONTROLS]\n[ Input ]\n");
    for (i = 0; i < CTL_COUNT && n < cap; i++) {
        n += (size_t)snprintf(out + n, cap - n, "Control - %s=\"(%d, %d)\"\n", k_cmds[i].key, g_bind[i].device, g_bind[i].code);
    }
    if (n >= cap) n = cap - 1;
    parent_of(path, dir, sizeof(dir));
    make_dirs(dir);
    ok = write_file(path, out, n);
    free(out);
    return ok;
}

/* ---- the controller file: the profile's (the game's path) or PS Vita.ini (the Vita's) ---- */

static int preset_find(const char *root, const char *name, char *found, size_t cap);
static int preset_dirs(const char *root, char dirs[2][PATH_CAP]);

/* The profile's controller file (Current Control File of the PLR, in the profile's folder). */
static void game_path(const char *player, char *out, size_t cap) {
    char dir[PATH_CAP], name[160], found[PATH_CAP];
    const char *control = settings_string("Current Control File", "Controller");
    out[0] = 0;
    if (!player || !player[0]) return;
    snprintf(dir, sizeof(dir), "%s/UserData/%s", plat_own_root(g_root), player);
    snprintf(name, sizeof(name), "%s.ini", control[0] ? control : "Controller");
    if (!find_ci(dir, name, found, sizeof(found))) snprintf(found, sizeof(found), "%s/%s", dir, name);
    str_copy(out, cap, found);
}

/* The Basic Controls list of the PC (sub_4E4630): Custom, Keyboard, then the first and second controllers' names
   ("Controller 1", "Controller 2" without one). The Vita keeps "Custom|PS Vita". */
static void basic_labels(void) {
    char text[200], names[2][64];
    int s;
    for (s = 0; s < 2; s++) {
        PlatJoyInfo ji;
        char *p;
        if (plat_joy_info(s, &ji) && ji.name[0]) str_copy(names[s], sizeof(names[s]), ji.name);
        else snprintf(names[s], sizeof(names[s]), "Controller %d", s + 1);
        for (p = names[s]; *p; p++) {
            if (*p == '|') *p = ' ';
        }
    }
    snprintf(text, sizeof(text), "Custom|Keyboard|%s|%s", names[0], names[1]);
    settings_basic_labels(g_game ? text : 0);
}

/* The sections of the game's controller file in its order (the keys sub_4A0310 registers in them): the game writes
   every key of its registry (sub_4A0270, at each save of the profile, sub_45C3B0); the port keeps the file's lines and
   adds one the file lacks at the end of its section, the section at the end of the file when there is none. */
static const char *const k_sections[] = {"Basic Controls", "General Controls", "Joystick", "Input", "Force Feedback"};

static const char *key_section(const char *key) {
    if (strncmp(key, "Control - ", 10) == 0) return "Input";
    if (strncmp(key, "Axis [", 6) == 0) return "Joystick";
    if (strncmp(key, "FFB ", 4) == 0) return "Force Feedback";
    if (strcasecmp(key, "Basic Controls") == 0) return "Basic Controls";
    return "General Controls";
}

/* The keys the game writes as whole numbers ("Basic Controls="0"", "Steering Wheel Range="270""); the others with five
   decimals ("0.50000"), as its files show them. A line already in the file keeps its own style. */
static int key_is_int(const char *key) {
    static const char *const ints[] = {
        "Basic Controls", "Analog Control Filter", "Filter Samples", "Fixed Rate Inputs", "Auto Reverse",
        "Keyboard Layout Override", "Keyboard Weighted", "Keyboard Flags", "Mimic Steering", "Gear Select Button Hold",
        "Alternate Neutral Activation", "Alternate Rearlook Activation", "Steering Wheel Range",
        "Minimum Controller Buttons", "FFB Device Type", "FFB Effects Level", "FFB Ignore Controllers",
        "FFB Throttle FX on steer axis", "FFB Brake FX on steer axis", "FFB steer vibe wave type",
        "FFB throttle vibe wave type", "FFB brake vibe wave type", "FFB rumble strip wave type",
    };
    size_t i;
    for (i = 0; i < sizeof(ints) / sizeof(ints[0]); i++) {
        if (strcasecmp(key, ints[i]) == 0) return 1;
    }
    return 0;
}

static void format_value(char *out, size_t cap, float v, int as_int) {
    if (as_int && v == floorf(v)) snprintf(out, cap, "%d", (int)v);
    else snprintf(out, cap, "%.5f", (double)v);
}

/* A line's key: the text before '=', trimmed, for a line that is neither a section, a comment nor blank; 0 otherwise. */
static size_t line_key(const char *p, const char *ve, char *key, size_t cap) {
    const char *eq;
    size_t n;
    while (p < ve && (*p == ' ' || *p == '\t')) p++;
    if (p >= ve || *p == '[' || *p == '/' || *p == ';') return 0;
    eq = memchr(p, '=', (size_t)(ve - p));
    if (!eq) return 0;
    n = (size_t)(eq - p);
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
    if (n == 0 || n >= cap) return 0;
    memcpy(key, p, n);
    key[n] = 0;
    return n;
}

/* The section a header line names ("[ Joystick ]" gives "Joystick", "[CONTROLS]" "CONTROLS"); 0 for another line. */
static int line_section(const char *p, const char *ve, char *name, size_t cap) {
    const char *q;
    size_t n;
    while (p < ve && (*p == ' ' || *p == '\t')) p++;
    if (p >= ve || *p != '[') return 0;
    q = memchr(p, ']', (size_t)(ve - p));
    if (!q) return 0;
    for (p++; p < q && *p == ' '; p++) {
    }
    while (q > p && q[-1] == ' ') q--;
    n = (size_t)(q - p);
    if (n >= cap) n = cap - 1;
    memcpy(name, p, n);
    name[n] = 0;
    return 1;
}

static int blank_line(const char *p, const char *ve) {
    for (; p < ve; p++) {
        if (*p != ' ' && *p != '\t') return 0;
    }
    return 1;
}

/* A line to add to a controller file: its section and its text (without the end of line). */
typedef struct AddLine {
    const char *section;
    char *text;
} AddLine;

static void out_put(char **out, size_t *n, size_t *cap, const char *s, size_t len) {
    if (*n + len + 1 > *cap) {
        *cap = (*n + len + 1) * 2;
        *out = xrealloc(*out, *cap);
    }
    memcpy(*out + *n, s, len);
    *n += len;
}

static void out_eol_before(char **out, size_t *n, size_t *cap, const char *eol) {
    if (*n > 0 && (*out)[*n - 1] != '\n') out_put(out, n, cap, eol, strlen(eol));
}

static void out_adds(char **out, size_t *n, size_t *cap, AddLine *add, unsigned char *done, int nadd, const char *section, const char *eol) {
    int i;
    for (i = 0; i < nadd; i++) {
        if (done[i] || strcasecmp(add[i].section, section) != 0) continue;
        out_eol_before(out, n, cap, eol);
        out_put(out, n, cap, add[i].text, strlen(add[i].text));
        out_put(out, n, cap, eol, strlen(eol));
        done[i] = 1;
    }
}

#define SECTIONS ((int)(sizeof(k_sections) / sizeof(k_sections[0])))

static int section_rank(const char *name) {
    int i;
    for (i = 0; i < SECTIONS; i++) {
        if (strcasecmp(k_sections[i], name) == 0) return i;
    }
    return -1;
}

/* A section the text lacks, made with its added lines. */
static void out_new_section(char **out, size_t *n, size_t *cap, AddLine *add, unsigned char *done, int nadd, const char *want, const char *eol) {
    int i, any = 0;
    for (i = 0; i < nadd && !any; i++) any = !done[i] && strcasecmp(add[i].section, want) == 0;
    if (!any) return;
    out_eol_before(out, n, cap, eol);
    out_put(out, n, cap, "[ ", 2);
    out_put(out, n, cap, want, strlen(want));
    out_put(out, n, cap, " ]", 2);
    out_put(out, n, cap, eol, strlen(eol));
    out_adds(out, n, cap, add, done, nadd, want, eol);
}

/* The text with the lines added at the end of their sections (before the blank lines that close a section); a section
   the text lacks is made at its place in the game's order (before the first later one the text has), any other at the
   end; an empty text starts with "[CONTROLS]". */
static char *with_additions(const char *text, size_t size, AddLine *add, int nadd, const char *eol, size_t *out_n) {
    size_t cap = size + 256, n = 0;
    char *out = xmalloc(cap), sec[64] = "";
    const char *p = text, *end = text + size, *blank = 0;
    unsigned char *done = xmalloc((size_t)(nadd > 0 ? nadd : 1)), have[SECTIONS];
    int i;
    size_t s;
    memset(done, 0, (size_t)(nadd > 0 ? nadd : 1));
    memset(have, 0, sizeof(have));
    for (p = text; p < end;) {
        /* The game's sections the text has. */
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *next = nl ? nl + 1 : end, *ve = nl ? nl : end;
        char name[64];
        if (ve > p && ve[-1] == '\r') ve--;
        if (line_section(p, ve, name, sizeof(name)) && section_rank(name) >= 0) have[section_rank(name)] = 1;
        p = next;
    }
    p = text;
    if (size == 0) {
        out_put(&out, &n, &cap, "[CONTROLS]", 10);
        out_put(&out, &n, &cap, eol, strlen(eol));
    }
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *next = nl ? nl + 1 : end, *ve = nl ? nl : end;
        char name[64];
        int header;
        if (ve > p && ve[-1] == '\r') ve--;
        if (blank_line(p, ve)) {
            if (!blank) blank = p;
            p = next;
            continue;
        }
        header = line_section(p, ve, name, sizeof(name));
        if (header) out_adds(&out, &n, &cap, add, done, nadd, sec, eol);
        if (header && section_rank(name) >= 0) {
            /* The game's sections before this one that the text lacks. */
            for (i = 0; i < section_rank(name); i++) {
                if (!have[i]) out_new_section(&out, &n, &cap, add, done, nadd, k_sections[i], eol);
            }
        }
        if (blank) {
            out_put(&out, &n, &cap, blank, (size_t)(p - blank));
            blank = 0;
        }
        out_put(&out, &n, &cap, p, (size_t)(next - p));
        if (header) str_copy(sec, sizeof(sec), name);
        p = next;
    }
    out_adds(&out, &n, &cap, add, done, nadd, sec, eol);
    if (blank) out_put(&out, &n, &cap, blank, (size_t)(end - blank));
    /* The sections still lacking: the game's, in its order, then any other. */
    for (s = 0; s < (size_t)SECTIONS + (size_t)nadd; s++) {
        out_new_section(&out, &n, &cap, add, done, nadd, s < (size_t)SECTIONS ? k_sections[s] : add[s - SECTIONS].section, eol);
    }
    free(done);
    *out_n = n;
    return out;
}

/* A key=value line written as the game writes it (sub_4A0270: the key, its value in quotes, the comment the game
   gives that key, none for a binding): comment "" none, else " // ...". */
static void line_with_value(char **out, size_t *n, size_t *cap, const char *p, const char *next, const char *ve, const char *value,
                            const char *comment) {
    const char *eq = memchr(p, '=', (size_t)(ve - p));
    out_put(out, n, cap, p, (size_t)(eq ? eq + 1 - p : ve - p));
    out_put(out, n, cap, "\"", 1);
    out_put(out, n, cap, value, strlen(value));
    out_put(out, n, cap, "\"", 1);
    out_put(out, n, cap, comment, strlen(comment));
    out_put(out, n, cap, ve, (size_t)(next - ve));
}

/* A file the game wrote: its header comment "//[[gMa1..." (the port's own files start otherwise). */
static int game_written(const uint8_t *text, size_t size) {
    return size >= 8 && memcmp(text, "//[[gMa1", 8) == 0;
}

/* The comments the game writes after its keys, as a file it wrote shows them: the controller file being written when
   the game wrote it, else the first of the controller folders' files written by this version of the game
   ("//[[gMa1.002f"), read once. */
static uint8_t *g_game_comments;
static size_t g_game_comments_size;
static int g_game_comments_read;

static void game_comments_load(void) {
    char dirs[2][PATH_CAP];
    int nd, d, i;
    if (g_game_comments_read) return;
    g_game_comments_read = 1;
    nd = preset_dirs(g_root, dirs);
    for (d = nd - 1; d >= 0 && !g_game_comments; d--) {
        char *names = 0;
        const char *q;
        int n = dir_list(dirs[d], &names);
        for (i = 0, q = names; i < n && q && !g_game_comments; i++, q += strlen(q) + 1) {
            char path[PATH_CAP];
            uint8_t *t = 0;
            size_t sz = 0;
            size_t l = strlen(q);
            if (l < 5 || strcasecmp(q + l - 4, ".ini") != 0) continue;
            snprintf(path, sizeof(path), "%s/%s", dirs[d], q);
            if (!read_file(path, &t, &sz)) continue;
            if (sz >= 13 && memcmp(t, "//[[gMa1.002f", 13) == 0) {
                g_game_comments = t;
                g_game_comments_size = sz;
            } else {
                free(t);
            }
        }
        free(names);
    }
}

/* The comment of a key's line in a text ("" when the text has the key without one, or not at all). */
static void comment_in(const uint8_t *text, size_t size, const char *key, char *out, size_t cap) {
    const char *p = (const char *)text, *end = p + size;
    out[0] = 0;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *next = nl ? nl + 1 : end, *ve = nl ? nl : end;
        char k[96];
        if (ve > p && ve[-1] == '\r') ve--;
        if (line_key(p, ve, k, sizeof(k)) && strcasecmp(k, key) == 0) {
            const char *eq = memchr(p, '=', (size_t)(ve - p)), *q = eq ? memchr(eq, '"', (size_t)(ve - eq)) : 0;
            const char *q2 = q ? memchr(q + 1, '"', (size_t)(ve - q - 1)) : 0;
            size_t len;
            if (!q2) return;
            len = (size_t)(ve - (q2 + 1));
            if (len >= cap) len = cap - 1;
            memcpy(out, q2 + 1, len);
            out[len] = 0;
            return;
        }
        p = next;
    }
}

static void game_comment(const uint8_t *file, size_t size, const char *key, char *out, size_t cap) {
    out[0] = 0;
    if (game_written(file, size)) {
        comment_in(file, size, key, out, cap);
        return;
    }
    game_comments_load();
    if (g_game_comments) comment_in(g_game_comments, g_game_comments_size, key, out, cap);
}

/* The controller file written as the game keeps it: each "Control - <name>" line gets its pair, each key of the file
   the menus set (with_keys: the keys settings.c holds for it, settings_controller_next) its value, every other line
   stays as it was; a command or a key the file lacks is added at the end of its section. A missing file is made
   ("[CONTROLS]" first; crlf_new its ends of line). Written only when it changes. */
static int write_ctrl_file(const char *path, int crlf_new, int with_keys) {
    uint8_t *text = 0;
    size_t size = 0, cap, n = 0, total;
    char *out, *full, dir[PATH_CAP];
    const char *p, *end, *eol;
    unsigned char seen[CTL_COUNT];
    struct { const char *key; float value; int found; } keys[256];
    AddLine add[CTL_COUNT + 256];
    int c, ok, nkeys = 0, nadd = 0, it = 0, k;
    const char *kk;
    float kv;
    if (!read_file(path, &text, &size)) size = 0;
    p = (const char *)text;
    end = p + size;
    eol = (size ? memchr(p, '\r', size) != 0 : crlf_new) ? "\r\n" : "\n";
    while (with_keys && nkeys < 256 && settings_controller_next(&it, &kk, &kv)) {
        keys[nkeys].key = kk;
        keys[nkeys].value = kv;
        keys[nkeys].found = 0;
        nkeys++;
    }
    cap = size + 256;
    out = xmalloc(cap);
    memset(seen, 0, sizeof(seen));
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *next = nl ? nl + 1 : end, *ve = nl ? nl : end;
        char key[96], value[48];
        int done = 0;
        if (ve > p && ve[-1] == '\r') ve--;
        if (line_key(p, ve, key, sizeof(key))) {
            if (strncmp(key, "Control - ", 10) == 0) {
                for (c = 0; c < CTL_COUNT && strcmp(key + 10, k_cmds[c].key) != 0; c++) {
                }
                if (c < CTL_COUNT) {
                    snprintf(value, sizeof(value), "(%d, %d)", g_bind[c].device, g_bind[c].code);
                    line_with_value(&out, &n, &cap, p, next, ve, value, "");
                    seen[c] = 1;
                    done = 1;
                }
            } else {
                for (k = 0; k < nkeys && strcasecmp(keys[k].key, key) != 0; k++) {
                }
                if (k < nkeys) {
                    const char *eq = memchr(p, '=', (size_t)(ve - p));
                    const char *dot = eq ? memchr(eq, '.', (size_t)(ve - eq)) : 0, *q2 = 0;
                    if (eq) {
                        const char *q = memchr(eq, '"', (size_t)(ve - eq));
                        q2 = q ? memchr(q + 1, '"', (size_t)(ve - q - 1)) : 0;
                    }
                    char comment[300];
                    /* The line's own style: a whole number without a decimal point stays one. */
                    format_value(value, sizeof(value), keys[k].value, !(dot && (!q2 || dot < q2)));
                    game_comment(text, size, key, comment, sizeof(comment));
                    line_with_value(&out, &n, &cap, p, next, ve, value, comment);
                    keys[k].found = 1;
                    done = 1;
                }
            }
        }
        if (!done) out_put(&out, &n, &cap, p, (size_t)(next - p));
        p = next;
    }
    for (c = 0; c < CTL_COUNT; c++) {
        char line[160];
        if (seen[c]) continue;
        snprintf(line, sizeof(line), "Control - %s=\"(%d, %d)\"", k_cmds[c].key, g_bind[c].device, g_bind[c].code);
        add[nadd].section = "Input";
        add[nadd++].text = xstrdup(line);
    }
    for (k = 0; k < nkeys; k++) {
        char line[460], value[48], comment[300];
        if (keys[k].found) continue;
        format_value(value, sizeof(value), keys[k].value, key_is_int(keys[k].key));
        game_comment(text, size, keys[k].key, comment, sizeof(comment));
        snprintf(line, sizeof(line), "%s=\"%s\"%s", keys[k].key, value, comment);
        add[nadd].section = key_section(keys[k].key);
        add[nadd++].text = xstrdup(line);
    }
    full = with_additions(out, n, add, nadd, eol, &total);
    for (k = 0; k < nadd; k++) free(add[k].text);
    free(out);
    parent_of(path, dir, sizeof(dir));
    make_dirs(dir);
    ok = total > 0 && size == total && memcmp(text, full, total) == 0 ? 1 : write_file(path, full, total);
    free(text);
    free(full);
    return ok;
}

/* Load (sub_4C31D0 -> sub_4A0130; Basic Controls with a controller's name, sub_4E4690): the preset's keys read over the
   current ones (sub_453790), the others keeping their values; the game writes them all into the profile's file at its
   next save. Here: the preset's text, plus each key line of the current file that the preset lacks, at the end of its
   section. *kept: how many such lines. */
static char *merge_over(const uint8_t *preset, size_t np, const uint8_t *cur, size_t nc, size_t *out_n, int *kept) {
    const char *p = (const char *)cur, *end = p + nc, *eol = np && memchr(preset, '\r', np) ? "\r\n" : "\n";
    char sec[64] = "", **pkeys = 0, *out;
    int npk = 0, cpk = 0, nadd = 0, cadd = 0, i;
    AddLine *add = 0;
    /* The keys of the preset. */
    {
        const char *q = (const char *)preset, *qe = q + np;
        while (q < qe) {
            const char *nl = memchr(q, '\n', (size_t)(qe - q)), *next = nl ? nl + 1 : qe, *ve = nl ? nl : qe;
            char key[96];
            if (ve > q && ve[-1] == '\r') ve--;
            if (line_key(q, ve, key, sizeof(key))) {
                if (npk == cpk) {
                    cpk = cpk ? 2 * cpk : 256;
                    pkeys = xrealloc(pkeys, (size_t)cpk * sizeof(*pkeys));
                }
                pkeys[npk++] = xstrdup(key);
            }
            q = next;
        }
    }
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *next = nl ? nl + 1 : end, *ve = nl ? nl : end;
        char key[96], name[64];
        if (ve > p && ve[-1] == '\r') ve--;
        if (line_section(p, ve, name, sizeof(name))) {
            str_copy(sec, sizeof(sec), name);
        } else if (line_key(p, ve, key, sizeof(key))) {
            for (i = 0; i < npk && strcasecmp(pkeys[i], key) != 0; i++) {
            }
            if (i == npk) {
                size_t len = (size_t)(ve - p);
                if (nadd == cadd) {
                    cadd = cadd ? 2 * cadd : 64;
                    add = xrealloc(add, (size_t)cadd * sizeof(*add));
                }
                add[nadd].section = xstrdup(sec[0] ? sec : key_section(key));
                add[nadd].text = xmalloc(len + 1);
                memcpy(add[nadd].text, p, len);
                add[nadd].text[len] = 0;
                nadd++;
            }
        }
        p = next;
    }
    out = with_additions((const char *)preset, np, add, nadd, eol, out_n);
    for (i = 0; i < npk; i++) free(pkeys[i]);
    for (i = 0; i < nadd; i++) {
        free((char *)add[i].section);
        free(add[i].text);
    }
    free(pkeys);
    free(add);
    *kept = nadd;
    return out;
}

/* A controller file the port wrote in its own format (the Vita's: "[CONTROLS]", "[ Input ]" and the bindings only, the
   Vita pad's codes), never one of the game's: a PC profile whose file a build before step D1 of the PC wrote so. */
static int port_format(const uint8_t *text, size_t size) {
    static const char head[] = "[CONTROLS]\n[ Input ]\n", joy[] = "[ Joystick ]";
    size_t i, jl = sizeof(joy) - 1;
    if (size < sizeof(head) - 1 || memcmp(text, head, sizeof(head) - 1) != 0) return 0;
    for (i = 0; i + jl <= size; i++) {
        if (memcmp(text + i, joy, jl) == 0) return 0;
    }
    return 1;
}

static void game_load(const char *player);

/* The profile's controller file written (saved, a binding captured, a preset loaded into it, made at a first load): the
   device of each slot remembered with it (PORT_KEEP_CONTROLLER_SLOTS; the platform does nothing with the choice off). */
static void slots_save(void) {
    if (g_game && !g_game_test && g_slots_path[0]) plat_joy_memory_save();
}

/* The memory's file of a controller file: its name with ".slots" for its extension (Controller.ini: Controller.slots). */
static void slots_path(const char *ctrl, char *out, size_t cap) {
    const char *slash = strrchr(ctrl, '/'), *dot = strrchr(ctrl, '.');
    size_t n = dot && (!slash || dot > slash) ? (size_t)(dot - ctrl) : strlen(ctrl);
    out[0] = 0;
    if (!ctrl[0]) return;
    snprintf(out, cap, "%.*s.slots", (int)n, ctrl);
}

/* A profile without a controller file of the game (none, or the port's own format): the game reads none, its bindings
   stay Basic Controls 2 or 1 (sub_4A3350), and its next save writes the file (written here at once). */
static void game_missing_file(void) {
    PlatJoyInfo ji;
    if (!g_path[0] || g_game_test) {
        game_load_base();
        return;
    }
    game_load_base();
    if (write_ctrl_file(g_path, 1, 0)) slots_save();
    {
        /* sub_4A1FD0 also sets the Basic Controls key: written with the file's keys (settings.c's hook). */
        const SettingDef *basic = settings_find("APP_SPINBOX_GAMEOPT_BASICCONTROLS");
        if (basic) settings_set(basic, dev_info(0, &ji) ? 2.0f : 1.0f);
    }
    ctl_log("controls: profile %s: no controller file of the game: Basic Controls %d (JOY1 %s), written as %s", g_player,
         dev_info(0, &ji) ? 2 : 1, dev_info(0, &ji) ? "plugged in" : "empty", g_path);
}

static void game_load(const char *player) {
    static int xinput_slots = -1, all_slots = -1;
    uint8_t *text = 0;
    size_t size = 0;
    int have, again = 0;
    tables();
    str_copy(g_player, sizeof(g_player), player ? player : "");
    game_path(g_player, g_path, sizeof(g_path));
    /* Port choices ~XInput Pads (a PC's XInput pads) and ~All Game Controllers (the controllers past the game's three):
       the slots were filled with their values at the last enumeration (the start: the machine's); a profile whose
       rfvita_options.ini asks otherwise has the devices enumerated again. */
    if (xinput_slots < 0) xinput_slots = port_fixed(PORT_XINPUT_PADS) >= 0.5f;
    if (all_slots < 0) all_slots = port_fixed(PORT_ALL_CONTROLLERS) >= 0.5f;
    if (port_on(PORT_XINPUT_PADS) != xinput_slots || port_on(PORT_ALL_CONTROLLERS) != all_slots) {
        xinput_slots = port_on(PORT_XINPUT_PADS);
        all_slots = port_on(PORT_ALL_CONTROLLERS);
        again = 1;
    }
    /* Port choice ~Controllers Keep Their Slots: the profile's memory of its slots read (made from the slots as they are
       at its first load); the devices enumerated again when it puts them elsewhere than they are (the start's
       enumeration came before any profile: DirectInput's order). Not in the test words' moment (nothing written). */
    if (!g_game_test) {
        slots_path(g_path, g_slots_path, sizeof(g_slots_path));
        if (plat_joy_memory(g_slots_path)) again = 1;
    }
    if (again) ffb_enumerate();
    dev_lock();
    g_slots = port_on(PORT_ALL_CONTROLLERS) ? PLAT_JOY_SLOTS_MAX : PLAT_JOY_SLOTS;
    dev_unlock();
    have = g_path[0] && read_file(g_path, &text, &size);
    if (have && port_format(text, size) && !g_game_test) {
        char old[PATH_CAP];
        snprintf(old, sizeof(old), "%s.old", g_path);
        ctl_log("controls: profile %s: %s is in the port's own format (bindings of the Vita's file, no [ Joystick ]): kept as %s, "
             "read as a missing file", g_player, g_path, old);
        if (write_file(old, text, size)) plat_remove(g_path);
        have = 0;
    }
    free(text);
    if (!have || !read_bindings(g_path, 0)) {
        game_missing_file();
    } else {
        PlatJoyInfo ji;
        int j1 = dev_info(0, &ji);
        ctl_log("controls: profile %s: %s read over Basic Controls %d (JOY1 %s%s%s): %d of the %d commands from the file, its Basic "
                "Controls %g (a value shown, no preset applied)",
                g_player, g_path, j1 ? 2 : 1, j1 ? "\"" : "empty", j1 ? ji.name : "", j1 ? "\"" : "", g_read_pairs, CTL_COUNT,
                (double)settings_value("Basic Controls", 0.0f));
    }
    basic_labels();
    /* The inputs made again with the profile's file (HWInput::Restart): the keyboard's cooperative level (Keyboard
       Flags, sub_4A8140), its force feedback effects. */
    plat_keyboard_flags((int)settings_value("Keyboard Flags", 1.0f));
    ffb_reset();
    /* Controller keys still in rfvita_options.ini (older builds) go to this file now its path is known. */
    settings_controller_flush();
}

/* settings.c's hook: the controller file's keys the menus set go into the path's controller file (the profile's on the
   game's path, as the game; PS Vita.ini on the Vita's, written only on the Vita). 0 when it cannot take them now (no
   profile, another profile's file, a test, a PC on the Vita's path): rfvita_options.ini keeps them. */
static int ctrl_keys_hook(const char *player) {
    if (g_game_test || !g_path[0]) return 0;
    if (g_game) {
        int ok = strcasecmp(player ? player : "", g_player) == 0 && write_ctrl_file(g_path, 1, 1);
        if (ok) slots_save();
        return ok;
    }
    return plat_id() == PLAT_VITA && write_ctrl_file(g_path, 0, 1);
}

const char *controls_file(void) {
    return g_path;
}

void controls_vita_file(const char *root, char *out, size_t cap) {
    snprintf(out, cap, "%s/UserData/Controller/PS Vita.ini", plat_own_root(root));
}

void controls_load(const char *root) {
    int hud = 1;
    tables();
    str_copy(g_root, sizeof(g_root), root);
    settings_on_controller_save(ctrl_keys_hook);
    /* The game's pairs (the PC; spec_pc_entrees 7.3): the profile's controller file, read with the profile. */
    g_game = !port_on(PORT_VITA_PAD_BINDINGS);
    if (g_game) {
        game_load(profile_current());
        return;
    }
    controls_vita_file(root, g_path, sizeof(g_path));
    if (!read_bindings(g_path, &hud)) {
        defaults();
        controls_save();
    } else if (!hud) {
        migrate_dpad();
        controls_save();
    }
    settings_controller_flush();
}

void controls_save(void) {
    if (g_game_test) return;
    if (g_game) {
        if (g_path[0] && write_ctrl_file(g_path, 1, 0)) slots_save();
        return;
    }
    /* The Vita's file (PS Vita.ini) is the console's: a PC on the Vita's path (a test, ~Vita Pad Bindings 1) reads it
       when it is there and keeps its layout in memory, never writing it. */
    if (g_path[0] && plat_id() == PLAT_VITA) write_ctrl_file(g_path, 0, 0);
}

void controls_set_player(const char *root, const char *player) {
    int game;
    if (!g_root[0]) return; /* before controls_load, which reads the profile already there */
    game = !port_on(PORT_VITA_PAD_BINDINGS);
    if (!game && !g_game) {
        /* The Vita's file belongs to no profile; the profile's controller keys left in rfvita_options.ini go to it. */
        settings_controller_flush();
        return;
    }
    if (!game) {
        g_game = 0;
        controls_load(root);
        return;
    }
    g_game = 1;
    game_load(player);
}

int controls_count(void) {
    return CTL_COUNT;
}

const char *controls_name(int cmd) {
    return valid(cmd) ? k_cmds[cmd].key : "";
}

const char *controls_shown_name(int cmd) {
    if (!valid(cmd)) return "";
    if (k_cmds[cmd].flags & CMD_QUICK_CHAT) {
        /* sub_4A55B0: the player file's text of that Quick Chat, compared without case. */
        const char *t = settings_string(k_cmds[cmd].key, "");
        if (strcasecmp(t, "/vote yes") == 0) return "Vote Yes";
        if (strcasecmp(t, "/vote no") == 0) return "Vote No";
        if (strcasecmp(t, "/ping") == 0) return "Ping";
    }
    return k_cmds[cmd].shown;
}

int controls_internal(int cmd) {
    return valid(cmd) ? k_cmds[cmd].internal : -1;
}

int controls_mode(int cmd) {
    tables();
    return valid(cmd) ? g_mode[cmd] : CTL_MODE_PRESS;
}

/* Names compare without case, '_' standing for a space (test words cannot hold spaces). */
static int name_is(const char *name, const char *want) {
    for (; *name && *want; name++, want++) {
        char a = *name == '_' ? ' ' : *name, b = *want;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return *name == 0 && *want == 0;
}

int controls_find(const char *name) {
    int c;
    if (!name || !name[0]) return -1;
    if (name[0] == '#') {
        c = atoi(name + 1);
        return valid(c) ? c : -1;
    }
    for (c = 0; c < CTL_COUNT; c++) {
        if (name_is(name, k_cmds[c].key)) return c;
    }
    for (c = 0; c < CTL_COUNT; c++) {
        if (name_is(name, k_cmds[c].shown)) return c;
    }
    return -1;
}

static const char *button_name(int bit) {
    switch (1u << bit) {
    case PLAT_BTN_SELECT: return "Select";
    case PLAT_BTN_START: return "Start";
    case PLAT_BTN_UP: return "D-Pad Up";
    case PLAT_BTN_RIGHT: return "D-Pad Right";
    case PLAT_BTN_DOWN: return "D-Pad Down";
    case PLAT_BTN_LEFT: return "D-Pad Left";
    case PLAT_BTN_LTRIGGER: return "L";
    case PLAT_BTN_RTRIGGER: return "R";
    case PLAT_BTN_TRIANGLE: return "Triangle";
    case PLAT_BTN_CIRCLE: return "Circle";
    case PLAT_BTN_CROSS: return "Cross";
    case PLAT_BTN_SQUARE: return "Square";
    case CTL_FRONT_TOUCH_BIT: return "Front Touch";
    default: return "Button";
    }
}

/* A pair the Vita cannot press (a PC key, another device), kept from a file, is named by its pair. */
/* The game's names (sub_4A6EB0): the key's or the controller element's, nothing for an unbound command (0, 89) nor for
   another type. */
static void game_binding_name(const Binding *b, char *out, size_t cap) {
    out[0] = 0;
    if (b->device == TYPE_KEY) {
        const char *n = key_name(b->code);
        if (n) str_copy(out, cap, n);
    } else if (b->device == TYPE_JOY) {
        joy_code_name(b->code, out, cap);
    } else if (b->device == TYPE_JOY_MORE) {
        more_code_name(b->code, out, cap);
    }
}

static void binding_name(const Binding *b, char *out, size_t cap) {
    if (g_game) {
        game_binding_name(b, out, cap);
        return;
    }
    if (is_pad(b)) {
        if (b->code <= AXIS_LAST) str_copy(out, cap, k_axis_names[b->code]);
        else str_copy(out, cap, button_name(b->code - BUTTON_BASE));
    } else if (is_unbound(b)) {
        str_copy(out, cap, "(none)");
    } else if (b->device == DEV_NONE) {
        snprintf(out, cap, "Keyboard %d", b->code);
    } else {
        snprintf(out, cap, "Device %d #%d", b->device, b->code);
    }
}

int controls_bound(int cmd) {
    /* The game's path: the game's "assigned" test (a key, a button, an axis: anything but (0, 89)). */
    if (g_game) return controls_assigned(cmd);
    return valid(cmd) && is_pad(&g_bind[cmd]);
}

int controls_assigned(int cmd) {
    return valid(cmd) && !is_unbound(&g_bind[cmd]);
}

int controls_gears_assigned(void) {
    int c;
    for (c = CTL_REVERSE; c <= CTL_SEVENTH_GEAR; c++) {
        if (controls_assigned(c)) return 1;
    }
    return 0;
}

void controls_binding_text(int cmd, char *out, size_t cap) {
    if (!valid(cmd)) {
        out[0] = 0;
        return;
    }
    binding_name(&g_bind[cmd], out, cap);
}

/* ---- the list and the wait for an input ---- */

int controls_rows(void) {
    tables();
    return g_row_count;
}

void controls_row_text(int row, char *out, size_t cap) {
    char bind[48];
    tables();
    if (row < 0 || row >= g_row_count) {
        out[0] = 0;
        return;
    }
    binding_name(&g_bind[g_row_cmd[row]], bind, sizeof(bind));
    /* The command's name and the binding's ("-EMPTY-" included) through the dictionary (sub_4C0CC0). */
    snprintf(out, cap, "%s\t%s", lang_tr(controls_shown_name(g_row_cmd[row])), lang_tr(bind));
}

/* One stick axis through the game's axis curve (spec_reglages B.2), with the controller file's Axis [00, a] keys:
   the raw range [0, 255] of the Vita stick, its centre c = Center x 255, a dead zone of half-width h = Dead Zone x
   255 / 2 around c only (the rest of the travel is spread to +-1, nothing dead at the ends), then
   g(y) = s y + (1 - s) y^2 with s = 2 Sensitivity (0.5 is linear). A raw 0 reads -1 as in the game. The sticks are
   DirectInput axes X, Y (left) and RX, RY (right): a choice of the port, a PC pad reports them the same way. */
static float stick_axis(int raw, int stick) {
    /* The keys of DirectInput axes X, Y, RX, RY (00, 01, 03, 04), by stick axis. */
    static const char *const keys[4][3] = {
        {"Axis [00, 00] Center", "Axis [00, 00] Dead Zone", "Axis [00, 00] Sensitivity"},
        {"Axis [00, 01] Center", "Axis [00, 01] Dead Zone", "Axis [00, 01] Sensitivity"},
        {"Axis [00, 03] Center", "Axis [00, 03] Dead Zone", "Axis [00, 03] Sensitivity"},
        {"Axis [00, 04] Center", "Axis [00, 04] Dead Zone", "Axis [00, 04] Sensitivity"},
    };
    float c, h, s, r = (float)raw, y, top;
    if (raw == 0) return -1.0f;
    c = fmaxf(0.0f, fminf(1.0f, settings_value(keys[stick][0], 0.5f))) * 255.0f;
    h = 0.5f * fmaxf(0.0f, fminf(1.0f, settings_value(keys[stick][1], 0.0f))) * 255.0f;
    s = 2.0f * fmaxf(0.0f, settings_value(keys[stick][2], 0.5f));
    if (r >= c) {
        if (r - h < c) return 0;
        top = 255.0f - h - c;
        y = top != 0 ? fminf(1.0f, (r - h - c) / top) : 0;
        return s * y + (1.0f - s) * y * y;
    }
    if (r + h > c) return 0;
    top = c - h;
    y = top != 0 ? fminf(1.0f, (c - r - h) / top) : 0;
    return -(s * y + (1.0f - s) * y * y);
}

/* A stick half-axis: the part of its axis on that side, 0..1 (left and up are the negative halves). With a cache (one
   frame's reading), each stick axis goes through its curve once. */
static float axis_value_cached(const PlatPad *pad, int code, float *cache, unsigned char *have) {
    int stick = (code - 1) / 2;
    float v;
    if (stick > 3) stick = 3;
    if (have && have[stick]) {
        v = cache[stick];
    } else {
        int raw = stick == 0 ? pad->lx : stick == 1 ? pad->ly : stick == 2 ? pad->rx : pad->ry;
        v = stick_axis(raw, stick);
        if (have) {
            cache[stick] = v;
            have[stick] = 1;
        }
    }
    if ((code & 1) == 1) v = -v;
    return v > 0 ? (v > 1.0f ? 1.0f : v) : 0.0f;
}

static float axis_value(const PlatPad *pad, int code) {
    return axis_value_cached(pad, code, 0, 0);
}

int controls_is_axis(int cmd) {
    if (g_game) {
        JoyElem e;
        return valid(cmd) && bind_elem(&g_bind[cmd], &e) && e.kind == EL_AXIS;
    }
    return valid(cmd) && is_pad(&g_bind[cmd]) && g_bind[cmd].code <= AXIS_LAST;
}

/* ---- the game's capture (spec_pc_entrees 2.8; sub_4D7150, sub_4ACFD0, sub_4ABE50, sub_4D6E00) ---- */

static int g_cap_center_axis = -1; /* the axis the candidate is a half of (slot * 8 + axis), -1 none */
static float g_cap_center;         /* the Center its capture gives */

/* A controller key of the file set now: for the session and in the profile's controller file (settings.c gives it to
   ctrl_keys_hook); the test words keep it for the run only. */
static void set_center(int s, int a, float v) {
    char key[40];
    snprintf(key, sizeof(key), "Axis [%02d, %02d] Center", s, a);
    ctl_log("controls: capture: Axis [%02d, %02d] Center set to %.2f (JOY%d %s)", s, a, (double)v, s + 1,
         (const char *[]){"X", "Y", "Z", "RX", "RY", "RZ", "S0", "S1"}[a]);
    if (g_game_test) {
        settings_test_value(key, v);
        return;
    }
    settings_put(key, v);
}

/* The log of a wait: the three slots' raw state each time it changes (buttons, hats, an axis moved by 0.05 of its
   travel since the last line), so that a player's try can be read back. */
static PlatJoyState g_cap_logged[PLAT_JOY_SLOTS_MAX];
static float g_cap_logged_p[PLAT_JOY_SLOTS_MAX][PLAT_JOY_AXES];
static int g_cap_logged_on[PLAT_JOY_SLOTS_MAX];

static void capture_log_devices(int force) {
    static const char *const axes[PLAT_JOY_AXES] = {"X", "Y", "Z", "RX", "RY", "RZ", "S0", "S1"};
    int s, a, h;
    for (s = 0; s < g_slots; s++) {
        char line[400];
        size_t n;
        int changed = force || g_jon[s] != g_cap_logged_on[s];
        if (!g_jon[s] && !changed) continue;
        /* Past the game's three (PORT_ALL_CONTROLLERS), an empty slot is not written. */
        if (s >= PLAT_JOY_SLOTS && !g_jon[s] && !g_cap_logged_on[s]) continue;
        if (g_jon[s] && !changed) {
            changed = g_js[s].buttons != g_cap_logged[s].buttons || g_js[s].lost != g_cap_logged[s].lost;
            for (h = 0; h < PLAT_JOY_HATS && !changed; h++) changed = g_js[s].hat[h] != g_cap_logged[s].hat[h];
            for (a = 0; a < PLAT_JOY_AXES && !changed; a++) changed = fabsf(g_jp[s][a] - g_cap_logged_p[s][a]) >= 0.05f;
        }
        if (!changed) continue;
        g_cap_logged_on[s] = g_jon[s];
        g_cap_logged[s] = g_js[s];
        memcpy(g_cap_logged_p[s], g_jp[s], sizeof(g_jp[s]));
        if (!g_jon[s]) {
            ctl_log("controls: capture: JOY%d empty", s + 1);
            continue;
        }
        n = (size_t)snprintf(line, sizeof(line), "controls: capture: JOY%d \"%s\"%s buttons 0x%08x hats", s + 1, g_ji[s].name,
                             g_js[s].lost ? " (lost: last values)" : "", g_js[s].buttons);
        for (h = 0; h < PLAT_JOY_HATS && n < sizeof(line); h++) n += (size_t)snprintf(line + n, sizeof(line) - n, " %d", g_js[s].hat[h]);
        if (n < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, " axes");
        for (a = 0; a < PLAT_JOY_AXES && n < sizeof(line); a++) {
            if (g_ji[s].axes & (1u << a)) n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %.2f", axes[a], (double)g_jp[s][a]);
        }
        ctl_log("%s", line);
    }
}

static void capture_game_open(void) {
    int s, a, type, code;
    char was[48];
    if (g_cap_cmd < 0) return;
    game_devices(key_dt());
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        for (a = 0; a < PLAT_JOY_AXES; a++) g_cap_p0[s][a] = g_jp[s][a];
        /* The port's pad in the menus (a PC's gamepad): the button that opened the wait is still held; like a key,
           taken at its press only, a button held now is an input once let go. */
        g_cap_held[s] = g_jon[s] ? g_js[s].buttons : 0;
    }
    g_cap_prev.device = -1;
    g_cap_all_keys0 = 1;
    controls_pair(g_cap_cmd, &type, &code);
    game_binding_name(&g_bind[g_cap_cmd], was, sizeof(was));
    ctl_log("controls: capture: waiting for %s (\"Control - %s\", #%d), now (%d, %d) %s; held at the start: 0x%08x 0x%08x 0x%08x",
         controls_shown_name(g_cap_cmd), k_cmds[g_cap_cmd].key, g_cap_cmd, type, code, was[0] ? was : "-", g_cap_held[0], g_cap_held[1],
         g_cap_held[2]);
    capture_log_devices(1);
}

/* The elements of the three controllers in the game's order (axes and sliders of the first, its buttons, its hats,
   then the second, the third): the last active one. An axis is active once its position has moved by more than 0.35 of
   its travel from where it was when the wait began (up: its + half, down: its -), a button while it is down, a hat's
   direction while the hat reads it exactly. */
static int capture_game_joy(Binding *out) {
    int s, a, b, h, d, have = 0;
    for (s = 0; s < g_slots; s++) {
        if (!g_jon[s]) continue;
        for (a = 0; a < PLAT_JOY_AXES; a++) {
            float dp = g_jp[s][a] - g_cap_p0[s][a];
            if (dp > 0.35f || dp < -0.35f) {
                *out = axis_pair(s, a, dp < 0);
                /* The calibration of a pedal on its own axis (point 3): the + half takes Center 0 when the axis started
                   under 0.075 of its travel, the - half 1 when it started over 0.925, otherwise 0.5. */
                g_cap_center_axis = s * PLAT_JOY_AXES + a;
                g_cap_center = dp > 0 ? (g_cap_p0[s][a] < 0.075f ? 0.0f : 0.5f) : (g_cap_p0[s][a] > 0.925f ? 1.0f : 0.5f);
                have = 1;
            }
        }
        g_cap_held[s] &= g_js[s].buttons;
        for (b = 0; b < g_jbuttons[s]; b++) {
            if (((g_js[s].buttons & ~g_cap_held[s]) >> b) & 1u) {
                *out = button_pair(s, b);
                g_cap_center_axis = -1;
                have = 1;
            }
        }
        for (h = 0; h < PLAT_JOY_HATS; h++) {
            if (h > 0 && h >= g_ji[s].hats) break;
            for (d = 0; d < 4; d++) {
                if (g_js[s].hat[h] == 9000 * d) {
                    *out = hat_pair(s, h, d);
                    g_cap_center_axis = -1;
                    have = 1;
                }
            }
        }
    }
    return have;
}

static int other_user_pair(const Binding *b) {
    int i;
    for (i = 0; i < CTL_COUNT; i++) {
        if (i != g_cap_cmd && g_bind[i].device == b->device && g_bind[i].code == b->code) return i;
    }
    return -1;
}

static void capture_game_end(void) {
    g_cap_cmd = -1;
    g_cap_all_keys0 = 0;
}

/* The binding taken (point 6): every command that had the same pair is unbound, the command gets it; a half-axis of
   the first or second controller whose other half another command holds puts the axis's Center back to 0.5 (a
   combined axis). Basic Controls goes back to Custom. */
static void capture_game_apply(void) {
    const SettingDef *basic = settings_find("APP_SPINBOX_GAMEOPT_BASICCONTROLS");
    JoyElem el;
    const JoyElem *e = bind_elem(&g_cap_new, &el) ? &el : 0;
    char name[48];
    int i;
    game_binding_name(&g_cap_new, name, sizeof(name));
    for (i = 0; i < CTL_COUNT; i++) {
        if (i != g_cap_cmd && g_bind[i].device == g_cap_new.device && g_bind[i].code == g_cap_new.code) {
            g_bind[i].device = TYPE_KEY;
            g_bind[i].code = UNBOUND_CODE;
            ctl_log("controls: capture: %s unbound (it had %s)", controls_shown_name(i), name);
        }
    }
    g_bind[g_cap_cmd] = g_cap_new;
    ctl_log("controls: capture: %s <- %s, pair (%d, %d)%s", controls_shown_name(g_cap_cmd), name, g_cap_new.device, g_cap_new.code,
         g_game_test ? " (test: nothing written)" : "");
    if (e && e->kind == EL_AXIS && e->slot < 2) {
        Binding other = axis_pair(e->slot, e->index, !e->sub);
        for (i = 0; i < CTL_COUNT; i++) {
            if (i != g_cap_cmd && g_bind[i].device == other.device && g_bind[i].code == other.code) {
                set_center(e->slot, e->index, 0.5f);
                break;
            }
        }
    }
    controls_save();
    if (basic && !g_game_test) settings_set(basic, 0);
    capture_game_end();
}

static void capture_game_unbind(void) {
    const SettingDef *basic = settings_find("APP_SPINBOX_GAMEOPT_BASICCONTROLS");
    ctl_log("controls: capture: Escape: %s unbound, pair (0, 89)", controls_shown_name(g_cap_cmd));
    g_bind[g_cap_cmd].device = TYPE_KEY;
    g_bind[g_cap_cmd].code = UNBOUND_CODE;
    controls_save();
    if (basic && !g_game_test) settings_set(basic, 0);
    capture_game_end();
}

/* One frame of the wait: the keyboard first (the first key pressed, every key a single press now), else the
   controllers. Escape unbinds the command (or, at the question, waits again); a reserved key says so and waits; a
   binding in use asks first, Enter overwrites and any other input waits again (a controller's input when it starts:
   one held from before the question does not answer it). */
static void capture_game_frame(void) {
    Binding cand = {TYPE_KEY, 0}, prev = g_cap_prev;
    int k, key = 0, have = 0;
    game_devices(key_dt());
    capture_log_devices(0);
    for (k = 1; k < 256 && !key; k++) {
        if (g_khit[k]) key = k;
    }
    if (key) {
        g_cap_prev.device = -1;
        ctl_log("controls: capture: key DIK %d %s", key, key_name(key) ? key_name(key) : "(no name: not taken)");
        if (key == DIK_ESCAPE) {
            if (g_cap_state == CAP_DUPLICATE) {
                ctl_log("controls: capture: Escape at the question: waiting again");
                g_cap_state = CAP_WAIT;
            } else {
                capture_game_unbind();
            }
            return;
        }
        if (g_cap_state == CAP_DUPLICATE) {
            if (key == DIK_RETURN) {
                capture_game_apply();
            } else {
                ctl_log("controls: capture: another key at the question: waiting again");
                g_cap_state = CAP_WAIT;
            }
            return;
        }
        if (key_reserved(key)) {
            ctl_log("controls: capture: Reserved Key");
            g_cap_state = CAP_RESERVED;
            return;
        }
        if (!key_name(key)) return;
        cand.device = TYPE_KEY;
        cand.code = key;
        g_cap_center_axis = -1;
        have = 1;
    } else {
        int ca = g_cap_center_axis;
        float cv = g_cap_center;
        have = capture_game_joy(&cand);
        g_cap_prev = have ? cand : (Binding){-1, 0};
        if (g_cap_state == CAP_DUPLICATE) {
            /* The question: a controller's input answers only when it starts. */
            g_cap_center_axis = ca;
            g_cap_center = cv;
            if (have && (prev.device != cand.device || prev.code != cand.code)) {
                ctl_log("controls: capture: a controller's input at the question: waiting again");
                g_cap_state = CAP_WAIT;
            }
            return;
        }
    }
    if (!have) return;
    if (g_cap_center_axis >= 0) set_center(g_cap_center_axis / PLAT_JOY_AXES, g_cap_center_axis % PLAT_JOY_AXES, g_cap_center);
    g_cap_new = cand;
    g_cap_other = other_user_pair(&cand);
    if (g_cap_other >= 0) {
        char name[48];
        game_binding_name(&cand, name, sizeof(name));
        ctl_log("controls: capture: %s, pair (%d, %d), is currently used for %s: Enter overwrites, Escape waits again", name, cand.device,
             cand.code, controls_shown_name(g_cap_other));
        g_cap_state = CAP_DUPLICATE;
        return;
    }
    capture_game_apply();
}

void controls_capture_row(int row) {
    tables();
    g_cap_cmd = row >= 0 && row < g_row_count ? g_row_cmd[row] : -1;
    g_cap_state = CAP_WAIT;
    if (g_game) {
        capture_game_open();
        return;
    }
    /* A stick already pushed is not an input: only a push past 0.7 after the wait began. */
    memset(g_axis_held, 1, sizeof(g_axis_held));
    if (g_cap_cmd >= 0) ctl_log("controls: capture: waiting for %s (\"Control - %s\", #%d)", controls_shown_name(g_cap_cmd), k_cmds[g_cap_cmd].key, g_cap_cmd);
}

int controls_capturing(void) {
    return g_cap_cmd >= 0;
}

/* The buttons the system keeps (PS button, volume, power, headphone plug): the "Reserved Key" of the Vita. */
static int reserved_bit(unsigned bit) {
    const unsigned pad = PLAT_BTN_SELECT | PLAT_BTN_START | PLAT_BTN_UP | PLAT_BTN_RIGHT | PLAT_BTN_DOWN | PLAT_BTN_LEFT |
                         PLAT_BTN_LTRIGGER | PLAT_BTN_RTRIGGER | PLAT_BTN_L1 | PLAT_BTN_R1 | PLAT_BTN_L3 | PLAT_BTN_R3 |
                         PLAT_BTN_TRIANGLE | PLAT_BTN_CIRCLE | PLAT_BTN_CROSS | PLAT_BTN_SQUARE | CTL_FRONT_TOUCH_BIT;
    return (bit & pad) == 0;
}

static int other_user(const Binding *b) {
    int i;
    for (i = 0; i < CTL_COUNT; i++) {
        if (i != g_cap_cmd && is_pad(&g_bind[i]) && g_bind[i].code == b->code) return i;
    }
    return -1;
}

static void capture_end(int take) {
    if (take) {
        char name[48];
        binding_name(&g_cap_new, name, sizeof(name));
        ctl_log("controls: capture: %s <- %s, pair (%d, %d)", controls_shown_name(g_cap_cmd), name, g_cap_new.device, g_cap_new.code);
    } else {
        ctl_log("controls: capture: Start: %s unchanged", controls_shown_name(g_cap_cmd));
    }
    if (take && (g_bind[g_cap_cmd].device != g_cap_new.device || g_bind[g_cap_cmd].code != g_cap_new.code)) {
        const SettingDef *basic = settings_find("APP_SPINBOX_GAMEOPT_BASICCONTROLS");
        g_bind[g_cap_cmd] = g_cap_new;
        controls_save();
        /* A binding changed by hand: Basic Controls goes back to Custom (spec 6.1). */
        if (basic) settings_set(basic, 0);
    }
    g_cap_cmd = -1;
}

int controls_feed_capture(const PlatPad *pad, unsigned pressed) {
    Binding cand = {DEV_NONE, 0};
    int axis, have = 0;
    if (g_cap_cmd < 0) return 0;
    if (g_game) {
        /* The game's devices, read by the capture itself (the pad stands for nothing here). */
        capture_game_frame();
        return 1;
    }
    if (pressed & PLAT_BTN_START) {
        /* Escape: the wait ends, the binding is unchanged. */
        capture_end(0);
        return 1;
    }
    if (pressed) {
        unsigned bit = pressed & (~pressed + 1u);
        if (reserved_bit(bit)) {
            g_cap_state = CAP_RESERVED;
            return 1;
        }
        cand.device = DEV_PAD;
        cand.code = BUTTON_BASE + bit_of(bit);
        have = 1;
    }
    for (axis = AXIS_FIRST; axis <= AXIS_LAST; axis++) {
        int on = axis_value(pad, axis) > 0.7f;
        if (on && !g_axis_held[axis] && !have) {
            cand.device = DEV_PAD;
            cand.code = axis;
            have = 1;
        }
        g_axis_held[axis] = (unsigned char)on;
    }
    if (!have) return 1;
    if (g_cap_state == CAP_DUPLICATE) {
        /* Enter (Cross) confirms the binding already in use; any other input waits again. */
        if (cand.code == BUTTON_BASE + bit_of(PLAT_BTN_CROSS)) capture_end(1);
        else g_cap_state = CAP_WAIT;
        return 1;
    }
    g_cap_new = cand;
    g_cap_other = other_user(&cand);
    if (g_cap_other >= 0) {
        g_cap_state = CAP_DUPLICATE;
        return 1;
    }
    capture_end(1);
    return 1;
}

void controls_query_text(int line, char *out, size_t cap) {
    char what[48];
    out[0] = 0;
    if (g_cap_cmd < 0) return;
    if (g_game) {
        /* The game's lines: the wait, the reserved key, the question of a binding in use; each part through the
           dictionary, the names of the keys and the commands too (sub_4D7150). */
        if (g_cap_state == CAP_DUPLICATE && g_cap_other >= 0) {
            if (line == 0) {
                game_binding_name(&g_cap_new, what, sizeof(what));
                snprintf(out, cap, "%s%s%s%s", lang_tr(what), lang_tr(" is currently used for "), lang_tr(controls_shown_name(g_cap_other)),
                         lang_tr("."));
            } else {
                snprintf(out, cap, "%s%s%s", lang_tr("Press "), lang_tr(key_name(DIK_RETURN)), lang_tr(" to overwrite or ESC to retry."));
            }
        } else if (line == 0) {
            snprintf(out, cap, "%s %s", lang_tr("Press key or controller (ESC to skip) -"), lang_tr(controls_shown_name(g_cap_cmd)));
        } else if (g_cap_state == CAP_RESERVED) {
            str_copy(out, cap, lang_tr("Reserved Key"));
        }
        return;
    }
    if (line == 0) {
        /* The PC's ESC is Start on the Vita. */
        snprintf(out, cap, "Press key or controller (START to skip) - %s", lang_tr(controls_shown_name(g_cap_cmd)));
    } else if (g_cap_state == CAP_RESERVED) {
        str_copy(out, cap, lang_tr("Reserved Key"));
    } else if (g_cap_state == CAP_DUPLICATE && g_cap_other >= 0) {
        binding_name(&g_cap_new, what, sizeof(what));
        snprintf(out, cap, "%s is currently used for %s. Press Cross to confirm.", what, lang_tr(controls_shown_name(g_cap_other)));
    }
}

/* Every command, every frame, read as the game reads its binding (spec_commandes 1.3): a half-axis gives its value and
   is "pressed" past 0.5 on every read; a button held is "pressed" for a HOLD command, only on the first read where it is
   down for the others. An unbound command reads nothing (the test word's hold aside). */
void controls_read(const PlatPad *pad, ControlState *out) {
    uint64_t t0 = thread_now_us();
    float axes[4];
    unsigned char have[4] = {0, 0, 0, 0};
    int c;
    tables();
    /* The direct gears' mode follows Gear Select Button Hold of the controller file, read again at every frame. */
    set_modes(settings_value("Gear Select Button Hold", 1.0f) > 0.5f);
    if (g_game) {
        (void)pad;
        read_game(out);
        g_last = *out;
        g_read_us = (unsigned)(thread_now_us() - t0);
        return;
    }
    for (c = 0; c < CTL_COUNT; c++) {
        const Binding *b = &g_bind[c];
        float v = 0;
        int axis = 0, down;
        if (b->device == DEV_PAD) {
            if (b->code >= AXIS_FIRST && b->code <= AXIS_LAST) {
                v = axis_value_cached(pad, b->code, axes, have);
                axis = 1;
            } else if (b->code >= BUTTON_BASE && b->code < BUTTON_BASE + 32) {
                v = (pad->buttons & (1u << (b->code - BUTTON_BASE))) ? 1.0f : 0.0f;
            }
        }
        if (g_test[c] > v) v = g_test[c];
        down = v > 0.5f;
        out->value[c] = v;
        out->edge[c] = (unsigned char)(down && !g_was_down[c]);
        out->pressed[c] = (unsigned char)(axis || g_mode[c] == CTL_MODE_HOLD ? down : out->edge[c]);
        g_was_down[c] = (unsigned char)down;
    }
    g_last = *out;
    g_read_us = (unsigned)(thread_now_us() - t0);
}

void controls_mask_keys(const unsigned char mask[256]) {
    if (mask) memcpy(g_kmask, mask, sizeof(g_kmask));
    else memset(g_kmask, 0, sizeof(g_kmask));
}

void controls_mask_joy(int slot, const ControlsJoyElems *want, const PlatJoyState *rest, int tol, ControlsJoyElems *taken) {
    ControlsJoyElems m;
    JoyElem e;
    memset(&m, 0, sizeof(m));
    if (slot >= 0 && slot < PLAT_JOY_SLOTS_MAX) {
        if (want) m = *want;
        /* Spectator Cameras' element stays the command's: it opens the drone and brings it back. */
        if (bind_elem(&g_bind[CTL_SPECTATOR_CAMERAS], &e) && e.slot == slot) {
            if (e.kind == EL_AXIS) m.axes &= ~(1u << e.index);
            else if (e.kind == EL_BUTTON) m.buttons &= ~(1u << e.index);
            else if (e.kind == EL_HAT && e.index == 0) m.hat0 &= ~(1u << e.sub);
        }
        dev_lock();
        g_jmask[slot] = m;
        if (rest && (m.axes | m.buttons | m.hat0)) {
            g_jrest[slot] = *rest;
            g_jtol[slot] = tol;
        }
        dev_unlock();
    }
    if (taken) *taken = m;
}

int controls_key_held(int dik) {
    return g_game && dik > 0 && dik < 256 && g_kdown[dik];
}

const ControlState *controls_last(void) {
    return &g_last;
}

void controls_test_hold(int cmd, float value) {
    if (valid(cmd)) g_test[cmd] = value < 0 ? 0 : value > 1.0f ? 1.0f : value;
}

unsigned controls_read_us(void) {
    return g_read_us;
}

/* Analog Control Filter (spec_reglages B.3.2; sub_4AD200, sub_4AD180, sub_4AD040): each input update puts the five
   values in their histories (10 deep); a value whose bit is in the mask (1 throttle, 2 brake, 4 handbrake, 8 steering,
   16 clutch) becomes the trimmed mean of its last Filter Samples values (3 to 10): sorted, the lowest and the highest
   left out, the mean of the others (the median of three). Without the input thread (Fixed Rate Inputs read as 0: one
   update a frame), one value a frame. */
void controls_analog_filter(float v[CTL_FILTERS]) {
    static float hist[CTL_FILTERS][10];
    int mask = (int)settings_value("Analog Control Filter", 0.0f), n = (int)settings_value("Filter Samples", 3.0f), k, i, j;
    if (n < 3) n = 3;
    if (n > 10) n = 10;
    for (k = 0; k < CTL_FILTERS; k++) {
        float s[10], sum = 0;
        memmove(&hist[k][1], &hist[k][0], 9 * sizeof(float));
        hist[k][0] = v[k];
        if (!(mask & (1 << k))) continue;
        memcpy(s, hist[k], (size_t)n * sizeof(float));
        for (i = 1; i < n; i++) {
            float x = s[i];
            for (j = i; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
            s[j] = x;
        }
        for (i = 1; i < n - 1; i++) sum += s[i];
        v[k] = sum / (float)(n - 2);
    }
}

/* ---- presets ---- */

/* The folder the port writes controller files in: its own copy of UserData/Controller. */
static void preset_dir(char *out, size_t cap) {
    snprintf(out, cap, "%s/UserData/Controller", plat_own_root(g_root));
}

/* The folders the controller files are read from (the game's ControllerDir): the port's own copy first, then the
   installation's, read only (a PC: a file added there after the first start; the Vita: one folder, the game's is its
   own). Returns how many. */
static int preset_dirs(const char *root, char dirs[2][PATH_CAP]) {
    snprintf(dirs[0], PATH_CAP, "%s/UserData/Controller", plat_own_root(root));
    snprintf(dirs[1], PATH_CAP, "%s/UserData/Controller", root);
    return strcasecmp(dirs[0], dirs[1]) != 0 ? 2 : 1;
}

/* A controller file by its name (without ".ini"): the own copy's, else the installation's. 1 when found. */
static int preset_find(const char *root, const char *name, char *found, size_t cap) {
    char dirs[2][PATH_CAP], file[PATH_CAP];
    int n = preset_dirs(root, dirs), d;
    snprintf(file, sizeof(file), "%s.ini", name);
    for (d = 0; d < n; d++) {
        if (find_ci(dirs[d], file, found, cap)) return 1;
    }
    return 0;
}

/* The game's order (sub_4E5700, its file list's sort 0): the file names, extension included, in ascending byte order
   (strcmp). The Vita's list keeps its order without case. */
static int cmp_game(const void *a, const void *b) {
    return strcmp(((const Preset *)a)->file, ((const Preset *)b)->file);
}

static int cmp_port(const void *a, const void *b) {
    return strcasecmp(((const Preset *)a)->shown, ((const Preset *)b)->shown);
}

static void presets_clear(void) {
    int i;
    for (i = 0; i < g_preset_count; i++) {
        free(g_presets[i].file);
        free(g_presets[i].shown);
    }
    g_preset_count = 0;
}

/* A controller file of the Vita's path: written by the port, its first line "[CONTROLS]" (the game's files start with
   their header comment "//[[gMa1...", whose DirectInput codes mean nothing on the Vita), with bindings. */
static int port_file(const char *path) {
    uint8_t *text = 0;
    size_t size = 0, k;
    int ok;
    /* The game's path offers every "*.ini" of the folder, as the game lists them without opening them (sub_4E5700). */
    if (g_game) return 1;
    if (!read_file(path, &text, &size)) return 0;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (k = 0; k < size; k++) {
        if (!text[k]) text[k] = ' '; /* the zero bytes of the oldest files' header line */
    }
    ok = strncmp((const char *)text, "[CONTROLS]", 10) == 0 && strstr((const char *)text, "Control - ") != 0;
    free(text);
    return ok;
}


/* The game's current name of the list (sub_4C5650): a file's name without its folder and extension, 25 characters at
   most. */
static void preset_set_current(const char *file) {
    size_t n = strlen(file);
    if (n > 4 && strcasecmp(file + n - 4, ".ini") == 0) n -= 4;
    if (n > 25) n = 25;
    memcpy(g_preset_cur, file, n);
    g_preset_cur[n] = 0;
}

/* PRESETS (APP_DROPDOWNSPINBOX_CONTROLLERFILE; sub_4E8BB0, sub_4E5700): the "*.ini" files of the controller folders,
   the own copy's winning over an installation's of the same name, sorted as the game sorts them and shown as it shows
   them (the name without its extension, in capitals). On the game's path every controller file but the Vita's own
   ("PS Vita", the Vita pad's codes, which mean nothing to the game's devices); on the Vita's, the port's files. The
   entry chosen before stays chosen (by name), else the first. */
void controls_presets_scan(void) {
    char dirs[2][PATH_CAP], *keep;
    int nd = preset_dirs(g_root, dirs), d, i;
    /* The entry chosen: the game's current name (sub_4D0C00; the first entry when it is empty); the Vita's, the one shown
       before, else its own file. */
    keep = xstrdup(g_game ? g_preset_cur : controls_preset_name()[0] ? controls_preset_name() : "PS Vita");
    presets_clear();
    for (d = 0; d < nd; d++) {
        char *names = 0;
        const char *p;
        int n = dir_list(dirs[d], &names);
        for (i = 0, p = names; i < n && p; i++, p += strlen(p) + 1) {
            size_t l = strlen(p), k;
            char path[PATH_CAP];
            int j, seen = 0;
            Preset e;
            if (l < 5 || strcasecmp(p + l - 4, ".ini") != 0) continue;
            for (j = 0; j < g_preset_count && !seen; j++) seen = strcasecmp(g_presets[j].file, p) == 0;
            if (seen) continue;
            if (g_game && strcasecmp(p, "PS Vita.ini") == 0) continue;
            snprintf(path, sizeof(path), "%s/%s", dirs[d], p);
            if (!port_file(path)) continue;
            e.file = xstrdup(p);
            e.shown = xstrdup(p);
            e.shown[l - 4] = 0;
            for (k = 0; g_game && e.shown[k]; k++) {
                if (e.shown[k] >= 'a' && e.shown[k] <= 'z') e.shown[k] = (char)(e.shown[k] - 'a' + 'A');
            }
            if (g_preset_count == g_preset_cap) {
                g_preset_cap = g_preset_cap ? 2 * g_preset_cap : 16;
                g_presets = xrealloc(g_presets, (size_t)g_preset_cap * sizeof(*g_presets));
            }
            g_presets[g_preset_count++] = e;
        }
        free(names);
    }
    qsort(g_presets, (size_t)g_preset_count, sizeof(*g_presets), g_game ? cmp_game : cmp_port);
    g_preset_pick = 0;
    for (i = 0; i < g_preset_count; i++) {
        if (keep[0] && strcasecmp(g_presets[i].shown, keep) == 0) g_preset_pick = i;
    }
    free(keep);
}

const char *controls_preset_name(void) {
    return g_preset_pick >= 0 && g_preset_pick < g_preset_count ? g_presets[g_preset_pick].shown : "";
}

void controls_preset_step(int dir) {
    if (g_preset_count <= 0) return;
    g_preset_pick = (g_preset_pick + dir + g_preset_count) % g_preset_count;
    /* The spinner gives the file chosen to the game's current name (sub_4C5650), the one Load reads. */
    if (g_game) preset_set_current(g_presets[g_preset_pick].file);
}

/* A controller file of UserData/Controller (the own copy's, else the installation's, read there) read over the path's
   controller file as the game reads a preset (merge_over: its keys over the current ones, the others kept), then the
   options and the bindings read again from it; only that controller file is written (the profile's; on the Vita
   PS Vita.ini). why: the log's word. 0 when there is no such file. */
static int file_load(const char *name, const char *why) {
    char found[PATH_CAP];
    uint8_t *text = 0, *cur = 0;
    size_t size = 0, ncur = 0, total = 0;
    char *merged;
    int ok, kept = 0;
    if (!g_path[0] || !preset_find(g_root, name, found, sizeof(found)) || !read_file(found, &text, &size)) {
        char dirs[2][PATH_CAP];
        int nd = preset_dirs(g_root, dirs);
        ctl_log("controls: %s \"%s\": no %s.ini in %s%s%s: nothing loaded", why, name, name, dirs[0], nd > 1 ? " nor " : "", nd > 1 ? dirs[1] : "");
        return 0;
    }
    /* The keys still waiting for the current file go to it first. */
    settings_save();
    if (!read_file(g_path, &cur, &ncur)) ncur = 0;
    merged = merge_over(text, size, cur, ncur, &total, &kept);
    free(text);
    free(cur);
    {
        char pdir[PATH_CAP];
        parent_of(g_path, pdir, sizeof(pdir));
        make_dirs(pdir);
    }
    ok = write_file(g_path, merged, total);
    free(merged);
    ctl_log("controls: %s \"%s\": %s read over %s (%d lines of it kept, the preset lacking them)%s", why, name, found, g_path, kept,
         ok ? "" : ": NOT written");
    if (!ok) return 0;
    slots_save();
    settings_load(g_root, g_game ? g_player : profile_current());
    if (g_game) {
        game_load(g_player);
    } else {
        read_bindings(g_path, 0);
        settings_controller_flush();
    }
    return 1;
}

void controls_basic(int value) {
    if (value <= 0) return;
    if (!g_game) {
        /* The Vita: "PS Vita", the port's layout. */
        controls_reset_defaults();
        return;
    }
    if (value == 2 || value == 3) {
        /* A controller's name (sub_4E4690): its own file in UserData/Controller when there is one; a "Logitech G27 Racing
           Wheel" takes LogitechG27.ini (whose Basic Controls is 2). */
        PlatJoyInfo ji;
        if (plat_joy_info(value - 2, &ji) && ji.name[0]) {
            if (strncmp(ji.name, "Logitech G27 Racing Wheel", 25) == 0 && file_load("LogitechG27", "Basic Controls")) return;
            if (file_load(ji.name, "Basic Controls")) return;
        }
    }
    game_basic_preset(value);
    ctl_log("controls: Basic Controls %d: the game's preset (sub_4A1FD0)", value);
    controls_save();
}

/* A profile created (sub_45C600; spec_pc_entrees 1.4): its controller file (Current Control File, in its folder) gets
   Basic Controls 2 with a first controller, 3 with only a second one, else 1 (sub_4A3430); then a "Logitech G25 Racing
   Wheel..." or "Logitech G27 Racing Wheel..." as the first controller reads LogitechG25.ini or LogitechG27.ini of
   UserData/Controller over it (the file whole: it names every key). Nothing on the Vita's path (one controller file for
   every profile). */
int controls_new_profile(const char *root, const char *player, char *note, size_t cap) {
    PlatJoyInfo ji;
    const char *preset = 0, *control;
    char dir[PATH_CAP], found[PATH_CAP], to[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0;
    int ok, j1, j2;
    if (cap) note[0] = 0;
    if (port_on(PORT_VITA_PAD_BINDINGS) || !player || !player[0]) return 0;
    control = settings_string("Current Control File", "Controller");
    snprintf(dir, sizeof(dir), "%s/UserData/%s", plat_own_root(root), player);
    snprintf(to, sizeof(to), "%s/%s.ini", dir, control[0] ? control : "Controller");
    make_dirs(dir);
    j1 = plat_joy_info(0, &ji);
    if (j1 && strncmp(ji.name, "Logitech G25 Racing Wheel", 25) == 0) preset = "LogitechG25";
    else if (j1 && strncmp(ji.name, "Logitech G27 Racing Wheel", 25) == 0) preset = "LogitechG27";
    if (preset && preset_find(root, preset, found, sizeof(found)) && read_file(found, &text, &size)) {
        ok = write_file(to, text, size);
        free(text);
        if (cap) snprintf(note, cap, "controls: new profile %s: JOY1 \"%s\": %s.ini %s as its controller file", player, ji.name, preset, ok ? "taken" : "NOT written");
        return ok;
    }
    {
        /* The game's Basic Controls, written in a new file, the bindings in use given back. */
        Binding keep[CTL_COUNT];
        PlatJoyInfo j2i;
        int value, keep_game;
        j2 = plat_joy_info(1, &j2i);
        value = j1 ? 2 : j2 ? 3 : 1;
        memcpy(keep, g_bind, sizeof(keep));
        keep_game = g_bind_game;
        /* The new profile's registry starts from the registration defaults (sub_4A34B0 resets every key). */
        game_registration();
        game_basic_preset(value);
        plat_remove(to);
        ok = write_ctrl_file(to, 1, 0);
        memcpy(g_bind, keep, sizeof(keep));
        g_bind_game = keep_game;
        if (cap) snprintf(note, cap, "controls: new profile %s: Basic Controls %d %s as its controller file", player, value, ok ? "written" : "NOT written");
        return ok;
    }
}

int controls_preset_load(void) {
    char path[PATH_CAP];
    const SettingDef *basic = settings_find("APP_SPINBOX_GAMEOPT_BASICCONTROLS");
    if (!controls_preset_name()[0]) return 0;
    if (g_game) {
        /* Load (sub_4C31D0): the game's current name, the file chosen last in the list (25 characters at most: a longer
           name is not found, and nothing is loaded, as in the game); empty, the entry shown (M). */
        char name[PATH_CAP];
        if (g_preset_cur[0]) {
            str_copy(name, sizeof(name), g_preset_cur);
        } else {
            str_copy(name, sizeof(name), g_presets[g_preset_pick].file);
            if (strlen(name) > 4) name[strlen(name) - 4] = 0;
        }
        return file_load(name, "Load");
    }
    /* The Vita's path: on the Vita, its PS Vita.ini read over as the game reads a preset; a PC (a test) keeps the
       bindings in memory. */
    if (plat_id() == PLAT_VITA) {
        if (!file_load(controls_preset_name(), "Load")) return 0;
    } else {
        if (!preset_find(g_root, controls_preset_name(), path, sizeof(path)) || !read_bindings(path, 0)) {
            ctl_log("controls: Load \"%s\": not read", controls_preset_name());
            return 0;
        }
        ctl_log("controls: Load \"%s\": %s read (the Vita's path on a PC: kept in memory)", controls_preset_name(), path);
        controls_save();
    }
    if (basic) settings_set(basic, 0);
    return 1;
}

int controls_preset_save(const char *name) {
    char dir[PATH_CAP], found[PATH_CAP], path[PATH_CAP];
    if (!name[0]) return -1;
    /* "Controller file already exists" for a name the list has, the installation's included; written in the own copy. */
    if (preset_find(g_root, name, found, sizeof(found))) {
        ctl_log("controls: Save \"%s\": %s already exists", name, found);
        return 0;
    }
    preset_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s.ini", dir, name);
    if (g_game || plat_id() == PLAT_VITA) {
        /* The path's controller file as it stands (its keys and bindings), under the new name. */
        uint8_t *text = 0;
        size_t size = 0;
        int ok;
        settings_save();
        controls_save();
        if (!read_file(g_path, &text, &size)) return -1;
        make_dirs(dir);
        ok = write_file(path, text, size);
        free(text);
        if (!ok) return -1;
        if (g_game) {
            /* sub_4CEEB0 -> sub_4A34B0: the registry's file becomes the preset saved; until the profile is read again,
               the game writes its controller keys and bindings there (spec_pc_entrees 14.2), not in the profile's. */
            str_copy(g_path, sizeof(g_path), path);
            ctl_log("controls: Save \"%s\": %s written; it is the controller file in use until the profile is read again (as the "
                    "game)", name, path);
        }
    } else if (!write_bindings(path)) {
        return -1;
    }
    ctl_log("controls: Save \"%s\": %s written", name, path);
    controls_presets_scan();
    {
        int i;
        for (i = 0; i < g_preset_count; i++) {
            if (strcasecmp(g_presets[i].shown, name) == 0) {
                g_preset_pick = i;
                if (g_game) preset_set_current(g_presets[i].file);
            }
        }
    }
    return 1;
}

void controls_reset_defaults(void) {
    if (g_game) game_basic_preset(1);
    else defaults();
    controls_save();
}

/* ---- the game's pairs for force feedback and the test words ---- */

int controls_game_pairs(void) {
    return g_game;
}

void controls_pair(int cmd, int *type, int *code) {
    *type = valid(cmd) ? g_bind[cmd].device : TYPE_KEY;
    *code = valid(cmd) ? g_bind[cmd].code : UNBOUND_CODE;
}

int controls_axis_binding(int cmd, int *slot, int *axis, int *half) {
    JoyElem e;
    if (!g_game || !valid(cmd) || !bind_elem(&g_bind[cmd], &e) || e.kind != EL_AXIS) return 0;
    *slot = e.slot;
    *axis = e.index;
    *half = e.sub;
    return 1;
}

int controls_steer_one_axis(void) {
    int sl, al, hl, sr, ar, hr;
    if (!controls_axis_binding(CTL_STEER_LEFT, &sl, &al, &hl) || !controls_axis_binding(CTL_STEER_RIGHT, &sr, &ar, &hr)) return 0;
    return sl == sr && al == ar && hl != hr && al <= PLAT_AXIS_RZ && sl >= 0 && sl < PLAT_JOY_SLOTS_MAX && g_jon[sl];
}

float controls_axis_position(int slot, int axis) {
    if (slot < 0 || slot >= PLAT_JOY_SLOTS_MAX || axis < 0 || axis >= PLAT_JOY_AXES || !g_jon[slot]) return 0;
    return g_jp[slot][axis];
}

/* The curve at a position p over the axis's range (sub_4A61D0: the raw value p R + min, without the rule of a raw 0). */
float controls_axis_curve_at(int slot, int axis, float p) {
    const AxisK *k;
    if (slot < 0 || slot >= PLAT_JOY_SLOTS_MAX || axis < 0 || axis >= PLAT_JOY_AXES || !g_jon[slot]) return 0;
    k = &g_jk[slot][axis];
    return curve_of(k, p * k->range + k->rmin);
}

int controls_code_value(int type, int code, float *value) {
    JoyElem e;
    int axis;
    *value = 0;
    if (type == TYPE_KEY) {
        if (code <= 0 || code >= 256) return 0;
        *value = g_kdown[code] ? 1.0f : 0;
        return 1;
    }
    if (!pair_elem(type, code, &e)) return 0;
    *value = elem_value(&e, &axis);
    return 1;
}

void controls_code_name(int type, int code, char *out, size_t cap) {
    Binding b;
    b.device = type;
    b.code = code;
    game_binding_name(&b, out, cap);
}

void controls_test_devices(const PlatJoyInfo *info, const int *on, const PlatJoyState *state, const unsigned char *keys) {
    int s;
    g_tdev = info != 0;
    if (!g_tdev) return;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        g_tjon[s] = on[s];
        g_tji[s] = info[s];
        g_tjs[s] = state[s];
    }
    memcpy(g_tkeys, keys, sizeof(g_tkeys));
}

void controls_test_poll(void) {
    if (!g_game || g_game_test) game_devices(key_dt());
}

void controls_test_no_devices(int on) {
    g_nodev = on != 0;
}

void controls_capture_command(int cmd) {
    int r;
    tables();
    for (r = 0; r < g_row_count; r++) {
        if (g_row_cmd[r] == cmd) {
            controls_capture_row(r);
            return;
        }
    }
}

int controls_capture_state(void) {
    return g_cap_cmd < 0 ? -1 : g_cap_state;
}

/* The game's path for the test words, nothing written to a file (the controller keys the capture sets are kept for
   the run only): on keeps the bindings in use and reads the profile's controller file; off gives them back. */
static Binding g_keep_bind[CTL_COUNT];
static int g_keep_game, g_keep_bind_game;
static char g_keep_path[PATH_CAP];

void controls_test_game(int on) {
    if (on && !g_game_test) {
        memcpy(g_keep_bind, g_bind, sizeof(g_bind));
        g_keep_game = g_game;
        g_keep_bind_game = g_bind_game;
        str_copy(g_keep_path, sizeof(g_keep_path), g_path);
        g_game_test = 1;
        g_game = 1;
        game_load(profile_current());
    } else if (!on && g_game_test) {
        memcpy(g_bind, g_keep_bind, sizeof(g_bind));
        g_game = g_keep_game;
        g_bind_game = g_keep_bind_game;
        str_copy(g_path, sizeof(g_path), g_keep_path);
        g_game_test = 0;
        g_cap_cmd = -1;
        g_cap_all_keys0 = 0;
        basic_labels();
    }
}

/* A binding for the test words (the game's pair), nothing written. */
void controls_test_bind(int cmd, int type, int code) {
    if (valid(cmd) && g_game_test) bind_pair(cmd, type, code);
}
