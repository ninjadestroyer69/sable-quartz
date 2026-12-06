/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "plat.h"

#include <stddef.h>

/* The 133 commands of the game's controller file ("Control - <name>"), in the file's order (spec_commandes 2,
   "Fich." column). Each has its number in the game's binding table ("Int.", controls_internal) and its read mode
   (controls_mode). The port binds none of them by default but its own layout (defaults(), controls.c); every one can be
   bound on the controls page and reads as in the game. */
enum {
    CTL_ACCELERATE,
    CTL_BRAKE,
    CTL_STEER_LEFT,
    CTL_STEER_RIGHT,
    CTL_SHIFT_UP,
    CTL_SHIFT_DOWN,
    CTL_NEUTRAL,
    CTL_REVERSE,
    CTL_FIRST_GEAR,
    CTL_SECOND_GEAR,
    CTL_THIRD_GEAR,
    CTL_FOURTH_GEAR,
    CTL_FIFTH_GEAR,
    CTL_SIXTH_GEAR,
    CTL_SEVENTH_GEAR,
    CTL_CLUTCH,
    CTL_TOGGLE_AI,
    CTL_DRIVER_HOT_SWAP,
    CTL_PASSENGER_SELECT,
    CTL_DISPLAY_MODE,
    CTL_PIT_REQUEST,
    CTL_PIT_MENU_UP,
    CTL_PIT_MENU_DOWN,
    CTL_PIT_MENU_INC,
    CTL_PIT_MENU_DEC,
    CTL_TC_OVERRIDE,
    CTL_LAUNCH_CONTROL,
    CTL_SPEED_LIMITER,
    CTL_BIAS_FORWARD,
    CTL_BIAS_REARWARD,
    CTL_INCREMENT_BOOST,
    CTL_DECREMENT_BOOST,
    CTL_TEMPORARY_BOOST,
    CTL_LOOK_LEFT,
    CTL_LOOK_RIGHT,
    CTL_REAR_LOOK,
    CTL_INSTANT_REPLAY,
    CTL_PAUSE,
    CTL_RESTART_RACE,
    CTL_TOGGLE_FREE_MOVE,
    CTL_ZERO_FREE_MOVE,
    CTL_VEHICLE_LABELS,
    CTL_IGNITION,
    CTL_STARTER,
    CTL_HORN,
    CTL_HEADLIGHTS,
    CTL_HANDBRAKE,
    CTL_LOOK_UP,
    CTL_LOOK_DOWN,
    CTL_LOOK_ROLL_LEFT,
    CTL_LOOK_ROLL_RIGHT,
    CTL_SEAT_FORE,
    CTL_SEAT_AFT,
    CTL_SEAT_UP,
    CTL_SEAT_DOWN,
    CTL_SCREENSHOT,
    CTL_TIME_ACCELERATION,
    /* The 11 aids (spec_commandes 13), Steering Help ... Auto Clutch. */
    CTL_STEERING_HELP,
    CTL_OPPOSITE_LOCK,
    CTL_BRAKING_HELP,
    CTL_STABILITY_CONTROL,
    CTL_SPIN_RECOVERY,
    CTL_INVULNERABILITY,
    CTL_AUTO_SHIFTING,
    CTL_TRACTION_CONTROL,
    CTL_ANTILOCK_BRAKES,
    CTL_AUTO_PIT_LANE,
    CTL_AUTO_CLUTCH,
    CTL_TOGGLE_MIRROR,
    /* HUD (spec_hud 6): the three toggles; the seven MFD page commands are at the end of the file. */
    CTL_TOGGLE_STATS,
    CTL_TOGGLE_TACH,
    CTL_CYCLE_MFD,
    CTL_TOGGLE_OVERLAYS,
    CTL_REALTIME_CHAT,
    CTL_QUICK_CHAT_1,
    CTL_QUICK_CHAT_2,
    CTL_QUICK_CHAT_3,
    CTL_QUICK_CHAT_4,
    CTL_QUICK_CHAT_5,
    CTL_QUICK_CHAT_6,
    CTL_QUICK_CHAT_7,
    CTL_QUICK_CHAT_8,
    CTL_QUICK_CHAT_9,
    CTL_QUICK_CHAT_10,
    CTL_QUICK_CHAT_11,
    CTL_QUICK_CHAT_12,
    CTL_EXT_UP,
    CTL_EXT_DOWN,
    CTL_EXT_LEFT,
    CTL_EXT_RIGHT,
    CTL_EXT_SELECT,
    CTL_EXT_CANCEL,
    CTL_VIEW_NEXT,
    CTL_VIEW_PREVIOUS,
    CTL_VIEW_ORIGINAL,
    CTL_DRIVING_CAMERAS,
    CTL_ONBOARD_CAMERAS,
    CTL_SWINGMAN_CAMERA,
    CTL_SPECTATOR_CAMERAS,
    CTL_TRACKING_CAMERAS,
    CTL_SWINGMAN_UP,
    CTL_SWINGMAN_DOWN,
    CTL_SWINGMAN_LEFT,
    CTL_SWINGMAN_RIGHT,
    CTL_SWINGMAN_ZOOM_IN,
    CTL_SWINGMAN_ZOOM_OUT,
    CTL_SWINGMAN_RESET,
    CTL_CAM_SLOW_MOVE,
    CTL_CAM_MOVE_FORWARD,
    CTL_CAM_MOVE_BACKWARD,
    CTL_CAM_MOVE_LEFT,
    CTL_CAM_MOVE_RIGHT,
    CTL_CAM_MOVE_UP,
    CTL_CAM_MOVE_DOWN,
    CTL_CAM_TILT_UP,
    CTL_CAM_TILT_DOWN,
    CTL_CAM_TILT_LEFT,
    CTL_CAM_TILT_RIGHT,
    CTL_CAM_TURN_LEFT,
    CTL_CAM_TURN_RIGHT,
    CTL_CAM_ZOOM_IN,
    CTL_CAM_ZOOM_OUT,
    CTL_HW_PLUGINS,
    CTL_PUSH_TO_TALK,
    CTL_CAMERA_CHANGE,
    CTL_RESET_FFB,
    CTL_STANDARD_DISPLAY,
    CTL_PIT_DISPLAY,
    CTL_VEHICLE_STATUS,
    CTL_DRIVING_AIDS,
    CTL_EXTRA_INFO,
    CTL_RACE_INFO,
    CTL_STANDINGS_DISPLAY,
    CTL_COUNT
};

/* The game's read modes (spec_commandes 1.3, sub_4AB1D0), by command:
   - CTL_MODE_PRESS: one press, one action. A button reads "pressed" on the first frame it is down, then nothing until
     it is let go;
   - CTL_MODE_REPEAT: the same with the keyboard's repeat on the PC (Display Mode, Pit Menu); a pad button is a plain
     press, as in the game;
   - CTL_MODE_HOLD: "pressed" while held.
   Whatever the mode, a command bound to a half-axis is "pressed" on every frame the axis is past 0.5 (no edge). The
   direct gears (Reverse ... Seventh Gear) are HOLD with "Gear Select Button Hold" = 1 (the default), PRESS with 0. */
enum { CTL_MODE_PRESS = 0, CTL_MODE_REPEAT = 1, CTL_MODE_HOLD = 2 };

/* Pad bit main.c sets while the front touch screen is touched (a free bit of PlatPad.buttons, plat.h), so a control can
   be bound to it like a button. */
#define CTL_FRONT_TOUCH_BIT PLAT_BTN_TOUCH

typedef struct ControlState {
    float value[CTL_COUNT];           /* 0..1: a half-axis's value, 1 for a button down */
    unsigned char pressed[CTL_COUNT]; /* the game's "pressed" byte, by the command's read mode (above) */
    unsigned char edge[CTL_COUNT];    /* went past 0.5 this frame: the port's own fronts (gears of the d-pad, MFD keys) */
} ControlState;

void controls_load(const char *root);
/* Writes the current bindings into the path's controller file: the profile's on the game's path, PS Vita.ini on the
   Vita's (on the Vita only). The file's other lines are kept; the controller keys the menus set go there too
   (settings.c's hook). */
void controls_save(void);
/* The Vita's controller file, UserData/Controller/PS Vita.ini in the port's own folder. */
void controls_vita_file(const char *root, char *out, size_t cap);
/* The path's controller file now ("" before controls_load): the profile's on the game's path, PS Vita.ini on the
   Vita's. */
const char *controls_file(void);
/* The log (main.c's log_line): the capture of the controls page, the presets loaded and saved, what is done with a
   profile's controller file. */
void controls_set_log(void (*fn)(const char *line));
int controls_count(void);
/* The command's key in the controller file ("Control - <name>"). */
const char *controls_name(int cmd);
/* The name the game's controls page shows (spec_commandes 1.1 and 18 point 4): "Throttle", "Clutch", "LCD Mode",
   "Request Pit", "Look Behind", "Toggle HUD MFD", "Cam Move Slowly", the Quick Chats' "Vote Yes" / "Vote No" / "Ping"
   when their text in the player file is /vote yes, /vote no, /ping... */
const char *controls_shown_name(int cmd);
/* The command's number in the game's binding table (0..132) and its read mode (CTL_MODE_*; the gears follow "Gear
   Select Button Hold" as the last controls_read saw it). */
int controls_internal(int cmd);
int controls_mode(int cmd);
/* A command by its key ("Pause", "Time Acceleration", spaces or '_'), or "#n" its number in the file; -1 none. */
int controls_find(const char *name);
void controls_binding_text(int cmd, char *out, size_t cap);
void controls_read(const PlatPad *pad, ControlState *out);
/* 1 when the command is bound to a stick half-axis (an analog control); a button is a digital control. */
int controls_is_axis(int cmd);
/* 1 when the command has a pad binding (one the Vita can press). */
int controls_bound(int cmd);
/* The game's "assigned" test (sub_4A4C60): the binding is not the unbound pair (0, 89) (nor the port's old (0, 0)),
   whatever its device; a PC key kept from a file counts. */
int controls_assigned(int cmd);
/* One of Reverse Gear ... Seventh Gear is assigned (spec_commandes 4.3: the "direct gears bound" flag). */
int controls_gears_assigned(void);
/* The input thread's sample of the commands cmds[0..n-1] (Fixed Rate Inputs, stepin.c): the game's controllers read now,
   each command's value and its raw "down" byte (no mode, no edge; a key as the last frame read it). Any thread. */
void controls_sample(const int *cmds, int n, float *value, unsigned char *down);
/* A key of the keyboard (its DIK code) held at the last reading, on the game's path (the Vita has no keyboard: 0). */
int controls_key_held(int dik);
/* Keys of the keyboard (DIK codes, mask[k] set) taken from the commands, the port's drone camera's while it flies
   (drone.h): they read as up for every command, and a key held when the mask goes stays up until it is let go. 0 gives
   them all back. */
void controls_mask_keys(const unsigned char mask[256]);
/* Elements of a game controller: its axes (bit PLAT_AXIS_*), its buttons (bit b: the button of rank b) and the
   directions of its hat 0 (bit k: 9000 k hundredths of a degree, the two diagonals beside it included). */
typedef struct ControlsJoyElems {
    unsigned axes, buttons, hat0;
} ControlsJoyElems;
/* Elements of the game controller in slot taken from the commands, the drone camera's pad while it flies (drone.h), as
   controls_mask_keys takes keys: want the elements asked (0: none), rest the device's state untouched, tol how far from
   its rest an axis still is at rest (raw units). A taken element reads at rest for every command, on every thread
   (controls_sample, controls_sample_steer too), and one held when the mask goes stays at rest until it is back there.
   An element bound to Spectator Cameras is never taken (the command opens the drone and brings it back): *taken gets
   want without it, the elements the drone may read. Once a frame, before the commands are read. */
void controls_mask_joy(int slot, const ControlsJoyElems *want, const PlatJoyState *rest, int tol, ControlsJoyElems *taken);
/* Last state read, for the options page test bars. */
const ControlState *controls_last(void);
/* Port tool (the test word "cmd=", main.c): the command reads as if a button (or its half-axis, when it is bound to
   one) were held at this value, through the same path as the pad (mode, edge, axis rule). 0 lets it go. */
void controls_test_hold(int cmd, float value);
/* Port tool: microseconds the last controls_read took (the "cmd timeacc:" line). */
unsigned controls_read_us(void);
/* The game's Analog Control Filter, once an input update (a frame): v the throttle, brake, handbrake, steering (right -
   left) and clutch values in this order (its mask's bits 1, 2, 4, 8, 16); those the mask names become the trimmed mean
   of their last Filter Samples values. The caller keeps a filtered value for a command bound to an axis only. */
enum { CTL_FILTER_THROTTLE, CTL_FILTER_BRAKE, CTL_FILTER_HANDBRAKE, CTL_FILTER_STEER, CTL_FILTER_CLUTCH, CTL_FILTERS };
void controls_analog_filter(float v[CTL_FILTERS]);

/* ---- the controls list of the options pages (spec_menus_seance_options 6.3, spec_commandes 1.1) ----
   The 133 commands of the game's controller file, in its order, under the names the game shows; none is hidden (a
   command marked CMD_HIDDEN in controls.c would be: one flag per command). Those the Vita cannot serve (network, plugins,
   voice chat, force feedback) are listed as the game lists them offline. A row is "name<TAB>binding". */
int controls_rows(void);
void controls_row_text(int row, char *out, size_t cap);
/* A press on a row: the wait for an input (POPUP_CONTROL_SET). Start is the Escape of the PC (the wait ends, the binding
   stays); a system button (PS, volume, power, headphones) is a "Reserved Key"; an input bound to another command asks
   first ("<input> is currently used for <command>."), Cross confirms (both commands keep it), any other input waits
   again; otherwise the input becomes the binding. */
void controls_capture_row(int row);
int controls_capturing(void);
/* While capturing, every input goes here. Returns 1 when the input was used. */
int controls_feed_capture(const PlatPad *pad, unsigned pressed);
/* The popup's two lines (APP_TEXTVALUE_CONTROLCONFIGQUERY, ...QUERYTWO). */
void controls_query_text(int line, char *out, size_t cap);

/* ---- presets (APP_DROPDOWNSPINBOX_CONTROLLERFILE, Load, NAME CONTROLLER) ----
   The *.ini of UserData/Controller written in the port's format (bindings only, no [ Joystick ] section: the files
   of the PC, with DirectInput codes, are not offered). */
void controls_presets_scan(void);
/* The preset shown by the spinner ("" without any). */
const char *controls_preset_name(void);
void controls_preset_step(int dir);
/* Load: the shown preset becomes the current bindings (saved to PS Vita.ini). 0 when it could not be read. */
int controls_preset_load(void);
/* Save under a new name (Ok of NAME CONTROLLER): 1 written, 0 the file already exists, -1 not written. */
int controls_preset_save(const char *name);
/* Basic Controls = "PS Vita": the port's default bindings (the game's path: Basic Controls 1, "Keyboard"). */
void controls_reset_defaults(void);

/* ---- the game's pairs (port choice PORT_VITA_PAD_BINDINGS off: the PC; spec_pc_entrees 2, 4, 7.3) ----
   controls_load reads the bindings of the profile's controller file (Current Control File of the PLR) with the game's
   pairs: (0, DIK code) a key, (1, code) an element of one of the three game controllers (plat.h's slots), the code
   alone naming the controller and the element; a command the file lacks gets the game's registration default. The
   keys read with their modes and the keyboard's repeat (0.5 s, then every 0.1 s, on the frame's real time), each
   controller's axes through the game's curve (Axis [s, a] keys), hats in exact directions only; an empty slot reads 0,
   a device's missing axis -1; a device lost keeps its last values (the platform's). The controls page's wait is the
   game's (an axis moved by more than 0.35 of its travel, its Center set by itself; Escape unbinds; overwriting unbinds
   the other command). The bindings and the Centers set are written back into that file. */
/* The profile changed (apps.c, after settings_load): the game's path reads its controller file. Nothing on the
   Vita's path. */
void controls_set_player(const char *root, const char *player);
/* A Basic Controls value chosen (spec_pc_entrees 2.7): the Vita's "PS Vita" (the port's layout); the game's 1 Keyboard, 2
   and 3 the first and second controllers (their own file in UserData/Controller when it exists, LogitechG27.ini for a
   G27, otherwise the game's preset). 0 (Custom) changes nothing. */
void controls_basic(int value);
/* A profile just created (apps.c, before it is loaded; sub_45C600, spec_pc_entrees 1.4 and 14): its controller file
   written with Basic Controls 2 (a first controller), 3 (only a second one) or 1; with a Logitech G25 or G27 Racing
   Wheel as the first controller, LogitechG25.ini or LogitechG27.ini instead. 1 when written (note: a line for the log).
   Nothing on the Vita's path. */
int controls_new_profile(const char *root, const char *player, char *note, size_t cap);
/* 1 on the game's path. */
int controls_game_pairs(void);
/* The binding's pair as the file writes it. */
void controls_pair(int cmd, int *type, int *code);
/* Force feedback (ffb.c): the command bound to a half of a controller's axis, its slot, axis (PLAT_AXIS_*) and half
   (0 +, 1 -); 0 otherwise (or on the Vita's path). The axis's position over its range at the last reading (0..1), and
   the game's curve at a position (sub_4A61D0). */
int controls_axis_binding(int cmd, int *slot, int *axis, int *half);
/* The steering is one stick's axis (padsteer.h): Steer Left and Steer Right the two halves of one axis (X..RZ, never a
   slider) of a controller there at the last reading. A wheel's steering is too: the caller tells them apart. */
int controls_steer_one_axis(void);
/* The steering command now (Steer Right less Steer Left, -1..1), its controllers read at once (plat_joy_sample): the
   force feedback thread's (ffb.c). *u_ext the same past the full command (the steering's axis scaled to the car's
   rotation, steering.h: the wheel past the car's lock, 1 plus its travel beyond in commands). 1 when either is a half
   of a controller's axis. Any thread. */
int controls_sample_steer(float *u, float *u_ext);
float controls_axis_position(int slot, int axis);
float controls_axis_curve_at(int slot, int axis, float p);
/* An element's value at the last reading of the game's devices (a key 0 / 1, a button, a hat's direction, an axis
   half 0..1), and its name ("JOY1 S1-", "ENTER"; "" without one). 0 when the pair names nothing. */
int controls_code_value(int type, int code, float *value);
void controls_code_name(int type, int code, char *out, size_t cap);

/* Port tools (test words "padcodes", "capturetest", inputtest.c). controls_test_devices: these devices instead of the
   platform's (info 0: the platform's again; PLAT_JOY_SLOTS_MAX of each); controls_test_poll: the game's devices read on the Vita's path or in the
   test's moment (once a frame); controls_test_game: the game's path for a moment with nothing written (1 on, 0 back to what was);
   controls_test_bind: a binding of that moment; controls_capture_command: the wait of the controls page for a command;
   controls_capture_state: -1 not waiting, else 0 waiting, 1 "Reserved Key", 2 the question of a binding in use. */
void controls_test_devices(const PlatJoyInfo *info, const int *on, const PlatJoyState *state, const unsigned char *keys);
void controls_test_poll(void);
void controls_test_game(int on);
void controls_test_bind(int cmd, int type, int code);
/* Test word "nopad" (main.c, while driving): 1 hides the platform's game devices, the three slots read empty and no key
   is down, whatever is plugged in (a test run then gives the same simulation on every machine); 0 reads them again. The
   devices a test gives (controls_test_devices) still count. */
void controls_test_no_devices(int on);
void controls_capture_command(int cmd);
int controls_capture_state(void);
