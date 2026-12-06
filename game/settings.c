/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "settings.h"

#include "common.h"
#include "controls.h"
#include "fsutil.h"
#include "lang.h"
#include "plat.h"
#include "port.h"
#include "profile.h"

#include <math.h>
#include <strings.h>

#define VALUES 1536
#define HASH 4096
#define STRINGS 96
#define GENERIC 64
#define JOY_DEFS 32

typedef struct Value {
    char key[48];
    float value;          /* in use */
    float kept;           /* what a save writes: the value read from a file or set in the menus; a test word changes
                             value only (settings_test_value), never this */
    unsigned char own;    /* set in the menus or read back from rfvita_options.ini: saved */
    unsigned char legacy; /* came from an old port-only key: a plain copy in the same file does not replace it */
    unsigned char ctrl;   /* read from the controller file */
    unsigned char port;   /* a port choice read from rfvita_options.ini (a key port_key names): written back as read */
} Value;

typedef struct Text {
    char key[48];
    char value[128];
    unsigned char own;
} Text;

static const char k_aid4[] = "Off|Low|Medium|High";
static const char k_aid3[] = "Off|Low|High";
static const char k_onoff[] = "Off|On";
static const char k_noyes[] = "No|Yes";
static const char k_detail[] = "Low|Medium|High|Full";
static const char k_level5[] = "Off|Low|Medium|High|Full";
static const char k_mult[] = "Off|Normal|X2|X3|X4|X5|X6|X7";
static const char k_flags[] = "None|Black Only|Full";
static const char k_failures[] = "Off|Normal|Time Scaled";
static const char k_finish[] = "% Track Default|Laps|Time|Laps and Time";
static const char k_start[] = "Standing|Formation/Standing|Rolling|Use Track Default|Fast Rolling";
/* The rules page's allowed aids (sub_4DD640: 0 "Disallowed"; 1 "Low Allowed" for traction control, ABS, stability, steering
   and braking help, "Up Allowed" for the shifting, else "Allowed"; 2 "Medium Allowed" for traction control and steering
   help, "Up or Down Only" for the shifting, else "Allowed"; 3 "Allowed") and the forced view (case 2: "Nose", ", " and
   "Cockpit", each translated: settings_text). Their values live in Multiplayer.ini (k_mp_file marks them). */
static const char k_mp_aid_lmh[] = "Disallowed|Low Allowed|Medium Allowed|Allowed";
static const char k_mp_aid_lh[] = "Disallowed|Low Allowed|Allowed";
static const char k_mp_aid_shift[] = "Disallowed|Up Allowed|Up or Down Only|Allowed";
static const char k_mp_aid_on[] = "Disallowed|Allowed";
static const char k_mp_view[] = "None|No Swingman|Nose, Cockpit|Cockpit|Tracking Cameras";
static const char k_mp_file[] = "<Multiplayer.ini>";
/* CONTROLS (Basic Controls): the Vita's "Custom|PS Vita"; the game's path of controls.c sets Custom, Keyboard and the
   two controllers' names (settings_basic_labels). */
#define BASIC_VITA "Custom|PS Vita"
static char g_basic_labels[200] = BASIC_VITA;
/* The drivers' spinners (sub_4DBF60, spec_menus_seance_options 13): AI Controls Driver's bit field 0..15 as the game
   names it for the player car's drivers ("None", "Driver 1", then with two drivers "Driver 2", "Drivers 1, 2"...), and
   Starting Driver's "Driver %d: <name>" per named driver; no page of the installed UI.OSC holds them (a mod's may). */
static char g_aicd_labels[256] = "None|Driver 1", g_sd_labels[300] = "";
/* The weather's spinner (sub_4E6DF0: Sunny, Overcast, Raining, Monsoon), with the port's fifth entry "Variable" when
   ~Variable Weather is on (settings_load): its value 4 is saved as the game's 4, "Changing weather" (race.c
   weather_option). */
#define WEATHER_GAME "Sunny|Overcast|Raining|Monsoon"
static char g_weather_labels[48] = WEATHER_GAME;

/* Labels are the spinner item lists of the game, in value order. Keys, defaults and bounds are those the game
   registers for the player file (see menu_audit.md, a local audit): per-mode options are the "QUICK " keys, the
   championship page writes the season keys of the career file and starts from the QUICK value. Slider ranges
   are the widget's when the game sets one (head movement, look ahead, exaggerate yaw), otherwise the key's. */
static const SettingDef k_defs[] = {
    /* ADVANCED DIFFICULTY (PLR [ DRIVING AIDS ], Auto Reverse in the controller file) */
    {"APP_SPINBOX_DRIVINGAID_STEERINGHELP", "Steering Help", SET_LIST, k_aid4, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_OPPOSITELOCK", "Opposite Lock", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_BRAKINGPOINT", "Brake Help", SET_LIST, k_aid3, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_DRIVINGASSIST", "Stability Control", SET_LIST, k_aid3, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_SPINRECOVERY", "Spin Recovery", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_INVULNERABILITY", "Invulnerability", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_SHIFTMODE", "Shift Mode", SET_LIST, "Off|Upshifts|Downshifts|On", 0, 0, 0, 3, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_THROTTLECONTROL", "Throttle Control", SET_LIST, k_aid4, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_ANTILOCKBRAKES", "Antilock Brakes", SET_LIST, k_aid3, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_AUTOCLUTCH", "Auto Clutch", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_AUTOREVERSE", "Auto Reverse", SET_LIST, k_onoff, 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_DRIVINGAID_AUTOPIT", "Autopit", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SLIDER_GAMEOPT_DAMAGEMULTIPLIER", "QUICK Damage Multiplier", SET_SLIDER, 0, 0, 200, 1, 50, "%.0f%%", 0, 0, 100, SLIDER_INT | SLIDER_KEEP},
    {"APP_SLIDER_GAMEOPT_AIDRIVERAGGRESSION", "AI Realism", SET_SLIDER, 0, 0, 1, 0.01f, 0.5f, 0, 0, 0, 0, SLIDER_KEEP},
    {"APP_SLIDER_GAMEOPT_AIDRIVERSTRENGTH", "QUICK AI Driver Strength", SET_SLIDER, 0, 70, 120, 1, 95, "%.0f%%", 0, 0, 0, SLIDER_INT | SLIDER_KEEP},

    /* ADVANCEDRULESPAGE + CIRCUIT INFORMATION (PLR [ Game Options ] / [ Race Conditions ] / [ Mechanical Failures ]) */
    {"APP_SPINBOX_RACECOND_FLAGRULES", "QUICK Flag Rules", SET_LIST, k_flags, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_GAMEOPT_FUELUSAGE", "QUICK Fuel Consumption Multiplier", SET_LIST, k_mult, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_TIREWEAR", "QUICK Tire Wear Multiplier", SET_LIST, k_mult, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_MECHFAIL_MECHFAILURE", "QUICK Failure Rate", SET_LIST, k_failures, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_GAMEOPT_PRIVATETESTDAY", "Private Test Day", SET_LIST, k_noyes, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_OPPONENTS", "QUICK Opponents", SET_RANGE, 0, 0, 103, 1, 9, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_QRSTARTPOS", "Starting Pos", SET_RANGE, 0, 0, 105, 1, 0, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_STARTINGTIME", "QUICK RaceStartingTime", SET_TIME, 0, -2, 1410, 30, 840, 0, 0},
    {"APP_SPINBOX_GAMEOPT_TIMESCALE", "QUICK RaceTimeScale", SET_RANGE, 0, -1, 60, 1, 5, "X%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_FORMATION", "QUICK Formation Lap", SET_LIST, k_start, 0, 0, 0, 3, 0, 0},
    {"APP_SPINBOX_GAMEOPT_RACEFINISHCRITERIA", "QUICK Race Finish Criteria", SET_LIST, k_finish, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_RACELAPS", "QUICK Race Laps", SET_RANGE, 0, 1, 1500, 1, 5, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_RACETIME", "QUICK Race Time", SET_RANGE, 0, 1, 1440, 1, 120, "%.0f minutes", 0},
    {"APP_SPINBOX_RACECOND_WEATHER", "QUICK Weather", SET_LIST, g_weather_labels, 0, 0, 0, 0, 0, 0},
    {"APP_CHECKBOX_RUNPRACTICE1", "Run Practice1", SET_CHECK, 0, 0, 1, 1, 1, 0, 0},
    {"APP_CHECKBOX_RUNQUALIFY", "Run Qualify", SET_CHECK, 0, 0, 1, 1, 1, 0, 0},
    {"APP_CHECKBOX_RUNWARMUP", "Run Warmup", SET_CHECK, 0, 0, 1, 1, 1, 0, 0},

    /* CAREER_OPTIONS_SELECT: season keys of the career file ("these override the plr file values") */
    {"APP_SPINBOX_CH_NUMOPPONENTS", "GAMEOPT_opponents", SET_RANGE, 0, 0, 103, 1, 9, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_CH_FUELUSAGE", "GAMEOPT_fuel_mult", SET_LIST, k_mult, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_CH_TIREWEAR", "GAMEOPT_tire_mult", SET_LIST, k_mult, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_CH_RACEFINISHCRITERIA", "GAMEOPT_race_finish_criteria", SET_LIST, k_finish, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_CH_RACELAPS", "GAMEOPT_race_laps", SET_RANGE, 0, 1, 1500, 1, 5, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_CH_RACETIME", "GAMEOPT_race_time", SET_RANGE, 0, 1, 1440, 1, 120, "%.0f minutes", 0},
    {"APP_SPINBOX_GAMEOPT_CH_STARTINGTIME", "RACECOND_race_starting_time", SET_TIME, 0, -2, 1410, 30, 840, 0, 0},
    {"APP_SPINBOX_GAMEOPT_CH_TIMESCALE", "RACECOND_race_timescale", SET_RANGE, 0, -1, 60, 1, 1, "X%.0f", 0},
    {"APP_SPINBOX_CH_MECHFAIL_MECHFAILURE", "MECHFAIL_rate", SET_LIST, k_failures, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_RACECOND_CH_FLAGRULES", "RACECOND_flag_rules", SET_LIST, k_flags, 0, 0, 0, 2, 0, 0},
    {"APP_SLIDER_GAMEOPT_CH_AIDRIVERSTRENGTH", "GAMEOPT_ai_driverstrength", SET_SLIDER, 0, 70, 120, 1, 95, "%.0f%%", 0, 0, 0, SLIDER_INT | SLIDER_KEEP},
    {"APP_SLIDER_GAMEOPT_CH_DAMAGEMULTIPLIER", "GAMEOPT_damagemultiplier", SET_SLIDER, 0, 0, 200, 1, 50, "%.0f%%", 0, 0, 100, SLIDER_INT | SLIDER_KEEP},

    /* Multiplayer host rules (pages not reachable on Vita): the MULTI keys of the player file */
    {"APP_SPINBOX_GAMEOPT_MP_FUELUSAGE", "MULTI Fuel Consumption Multiplier", SET_LIST, k_mult, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_MP_TIREWEAR", "MULTI Tire Wear Multiplier", SET_LIST, k_mult, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_MP_RACEFINISHCRITERIA", "MULTI Race Finish Criteria", SET_LIST, k_finish, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_MP_RACELAPS", "MULTI Race Laps", SET_RANGE, 0, 1, 1500, 1, 5, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_MP_RACETIME", "MULTI Race Time", SET_RANGE, 0, 1, 1440, 1, 120, "%.0f minutes", 0},
    {"APP_SPINBOX_GAMEOPT_MP_STARTINGTIME", "MULTI RaceStartingTime", SET_TIME, 0, -2, 1410, 30, 840, 0, 0},
    {"APP_SPINBOX_GAMEOPT_MP_TIMESCALE", "MULTI RaceTimeScale", SET_RANGE, 0, -1, 60, 1, 5, "X%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_MP_FORMATION", "MULTI Formation Lap", SET_LIST, k_start, 0, 0, 0, 3, 0, 0},
    {"APP_SPINBOX_RACECOND_MP_FLAGRULES", "MULTI Flag Rules", SET_LIST, k_flags, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_MP_MECHFAIL_MECHFAILURE", "MULTI Failure Rate", SET_LIST, k_failures, 0, 0, 0, 2, 0, 0},
    {"APP_SLIDER_GAMEOPT_MP_AIDRIVERSTRENGTH", "MULTI AI Driver Strength", SET_SLIDER, 0, 70, 120, 1, 95, "%.0f%%", 0, 0, 0, SLIDER_INT | SLIDER_KEEP},
    {"APP_SLIDER_GAMEOPT_MP_DAMAGEMULTIPLIER", "MULTI Damage Multiplier", SET_SLIDER, 0, 0, 200, 1, 50, "%.0f%%", 0, 0, 100, SLIDER_INT | SLIDER_KEEP},
    {"APP_SPINBOX_GAMEOPT_FIXEDSETUPS", "Fixed Setups", SET_LIST, k_noyes, 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_GAMEOPT_FIXEDUPGRADES", "Fixed Upgrades", SET_LIST, k_noyes, 0, 0, 0, 0, 0, 0},
    /* The rules page's server options (MPRULESSETTINGS, "MULTIPLAYER DIFFICULTY"): Multiplayer.ini's Allowed ... and
       Forced Driving View (spec_multijoueur 2), not the player file's: read and written there (k_mp_file, net.c), each
       step by one with a wrap at its bounds (sub_4DD520), its text by the aid and the level (sub_4DD640). Auto Lift and
       Auto Blip have no gizmo. Their defaults are the keys'. */
    {"APP_SPINBOX_MULTIALLOWEDAID_THROTTLE", "Allowed Traction Control", SET_LIST, k_mp_aid_lmh, 0, 0, 0, 3, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_ANTILOCK", "Allowed Antilock Brakes", SET_LIST, k_mp_aid_lh, 0, 0, 0, 2, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_STABILITY", "Allowed Stability Control", SET_LIST, k_mp_aid_lh, 0, 0, 0, 2, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_AUTOSHIFT", "Allowed Auto Shift", SET_LIST, k_mp_aid_shift, 0, 0, 0, 3, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_AUTOCLUTCH", "Allowed Auto Clutch", SET_LIST, k_mp_aid_on, 0, 0, 0, 1, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_INVULNERABLE", "Allowed Invulnerability", SET_LIST, k_mp_aid_on, 0, 0, 0, 0, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_OPPOSITE", "Allowed Opposite Lock", SET_LIST, k_mp_aid_on, 0, 0, 0, 1, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_STEERING", "Allowed Steering Help", SET_LIST, k_mp_aid_lmh, 0, 0, 0, 2, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_BRAKING", "Allowed Brake Help", SET_LIST, k_mp_aid_lh, 0, 0, 0, 2, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_SPINRECOVERY", "Allowed Spin Recovery", SET_LIST, k_mp_aid_on, 0, 0, 0, 1, 0, k_mp_file},
    {"APP_SPINBOX_MULTIALLOWEDAID_AUTOPIT", "Allowed Auto Pit", SET_LIST, k_mp_aid_on, 0, 0, 0, 1, 0, k_mp_file},
    {"APP_SPINBOX_MULTIFORCEDRIVINGVIEW", "Forced Driving View", SET_LIST, k_mp_view, 0, 0, 0, 0, 0, k_mp_file},
    /* The network settings' REFRESH LIST TYPE (MPSETTINGS): Multiplayer.ini's Multiplayer Enum Type, 0 the LAN, 1 the
       Internet (the port's: the DHT's list with the LAN and the favourites, step 4). */
    {"APP_SPINBOX_MULTIGAMEENUMERATIONTYPE", "Multiplayer Enum Type", SET_LIST, "LAN|Internet", 0, 0, 0, 1, 0, k_mp_file},

    /* ADVDISPLAYWORLDPAGE (PLR [ Graphic Options ], units in [ Game Options ]) */
    {"APP_SPINBOX_VIDEO_TRACKDETAIL", "Track Detail", SET_LIST, k_detail, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_PLAYERDETAIL", "Player Detail", SET_LIST, k_detail, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_OPPONENTDETAIL", "Opponent Detail", SET_LIST, k_detail, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_VIDEO_TEXTUREDETAIL", "Texture Detail", SET_LIST, k_detail, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_TEXTUREFILTER", "Texture Filter", SET_LIST, "Bilinear|Trilinear|X2 Anisotropic|X4 Anisotropic|X8 Anisotropic|X16 Anisotropic", 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_SPECIALFX", "Special FX", SET_LIST, k_level5, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_SHADOWS", "Shadows", SET_LIST, "Off|Low|Medium|High|Max", 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_SHADOWBLUR", "Shadow Blur", SET_LIST, "Off|Fixed", 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_VISIBLEVEHICLES", "Max Visible Vehicles", SET_RANGE, 0, 6, 105, 1, 20, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_PLAYMOVIES", "Play Movies", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_KPH_OR_MPH", "Speed Units", SET_LIST, "MPH|KPH", 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GAMEOPT_UNITS", "Measurement Units", SET_LIST, "Metric|Imperial", 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_GAMEOPT_HUD", "HUD", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_STARTINGVIEW", "Starting View", SET_LIST, "TV Cockpit|Cockpit|Nose|Swingman", 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_REARVEIW", "Rearview", SET_LIST, "Off|Center and Side|Center only|Side only", 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_FOV", "Vertical FOV Angle", SET_RANGE, 0, 34, 100, 1, 34, "%.0f", 0},
    {"APP_SPINBOX_GRAPHOPT_MOVINGSWHEEL", "Steering Wheel", SET_LIST, "Moving|Non-moving|None", 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_GRAPHOPT_MINFRAMERATE", "Auto Detail Framerate", SET_RANGE, 0, 0, 60, 5, 0, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_MESSAGECENTERDETAIL", "Message Center Detail", SET_LIST, k_aid4, 0, 0, 0, 3, 0, 0},

    /* ADVANCED SOUND (PLR [ Sound Options ], spotter in [ Game Options ]) */
    {"APP_SLIDER_SOUND_MUSICVOLUME", "Music Volume", SET_SLIDER, 0, 0, 1, 0.01f, 0.35f, 0, 0, 0, 0, SLIDER_CUT},
    {"APP_SLIDER_SOUND_SOUNDFXVOLUME", "SoundFX Volume", SET_SLIDER, 0, 0, 1, 0.01f, 1, 0, 0, 0, 0, SLIDER_CUT},
    {"APP_SLIDER_SOUND_ENGINEVOLUME", "Engine Volume", SET_SLIDER, 0, 0, 1, 0.01f, 1, 0, 0, 0, 0, SLIDER_CUT},
    {"APP_SLIDER_SOUND_PLAYERVOLUME", "Player Volume Ratio", SET_SLIDER, 0, 0, 1, 0.01f, 1, 0, 0, 0, 0, SLIDER_CUT},
    {"APP_SLIDER_SOUND_OPPONENTVOLUME", "Other Volume Ratio", SET_SLIDER, 0, 0, 1, 0.01f, 0.7f, 0, 0, 0, 0, SLIDER_CUT},
    {"APP_SLIDER_SOUND_SPOTTERVOLUME", "Spotter Volume", SET_SLIDER, 0, 0, 1, 0.01f, 1, 0, 0, 0, 0, SLIDER_CUT},
    {"APP_SPINBOX_SOUND_CHANNELS", "Maximum Effects", SET_RANGE, 0, 1, 64, 1, 16, "%.0f", 0},
    {"APP_SPINBOX_GAMEOPT_SPOTTERDETAIL", "Spotter Detail", SET_LIST, k_level5, 0, 0, 0, 3, 0, 0},
    {"APP_SPINBOX_GAMEOPT_SPOTTERLAPTIMES", "Spotter Laptimes", SET_LIST, "Never|Except For Race|Always", 0, 0, 0, 2, 0, 0},

    /* FORCEFEEDBACK (controller file [ Force Feedback ]) */
    {"APP_SPINBOX_FORCEFB_CONTROLTYPE", "FFB Device Type", SET_LIST, "Off|Wheel|Joystick|Game Pad", 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_FORCEFB_DETAILLEVEL", "FFB Effects Level", SET_LIST, "No Effects|Low|Medium|High|Full|Custom", 0, 0, 0, 0, 0, 0},
    /* The strength slider goes from -100 % to 100 % (sub_4C7700): its own value, which the page reads from FFB Gain and
       the sign of FFB steer force input max, and writes back to them and to the sign of FFB rumble strip pull factor
       (settings_ffb_strength_load, settings_ffb_strength_apply; spec_pc_entrees 18). */
    {"APP_SLIDER_FORCEFEEDBACKSTRENGTH", SETTINGS_FFB_STRENGTH, SET_SLIDER, 0, -1, 1, 0.01f, 0, 0, 0, 0, 0, SLIDER_CUT},

    /* ADVANCED KEYBOARD / RATES (controller file [ General Controls ], view sliders in PLR [ Graphic Options ]) */
    {"APP_SLIDER_GAMEOPT_KEYBOARDSTEERING", "Keyboard Steering", SET_SLIDER, 0, 0, 1, 0.01f, 0.2f, 0, 0, 0.1f, 1, SLIDER_NO_ARROWS},
    {"APP_SLIDER_GAMEOPT_KEYBOARDTHROTTLE", "Keyboard Throttle", SET_SLIDER, 0, 0, 1, 0.01f, 0.5f, 0, 0, 0.1f, 1, SLIDER_NO_ARROWS},
    {"APP_SLIDER_GAMEOPT_KEYBOARDBRAKE", "Keyboard Brake", SET_SLIDER, 0, 0, 1, 0.01f, 0.5f, 0, 0, 0.1f, 1, SLIDER_NO_ARROWS},
    {"APP_SLIDER_GAMEOPT_KEYBOARDCLUTCH", "Keyboard Clutch", SET_SLIDER, 0, 0, 1, 0.01f, 0.2f, 0, 0, 0.1f, 1, SLIDER_NO_ARROWS},
    {"APP_SLIDER_DRIVINGAID_SPEEDSENSITIVITY", "Speed Sensitive Steering", SET_SLIDER, 0, 0, 1, 0.01f, 0.6f, 0, 0, 0, 0, SLIDER_SHARE | SLIDER_NO_ARROWS},
    {"APP_SLIDER_GRAPHOPT_LOOKAHEADANGLE", "Lookahead Angle", SET_SLIDER, 0, 0, 0.2f, 0.002f, 0, 0, 0, 0, 0, SLIDER_SHARE | SLIDER_NO_ARROWS},
    {"APP_SLIDER_GRAPHOPT_HEADPHYSICS", "Head Physics", SET_SLIDER, 0, 0.5f, 1, 0.01f, 1, 0, 0, 0, 1, SLIDER_SHARE | SLIDER_NO_ARROWS},
    {"APP_SLIDER_GRAPHOPT_EXAGGERATEYAW", "Exaggerate Yaw", SET_SLIDER, 0, -1, 1, 0.01f, 0.2f, 0, 0, -0.8f, 0.8f, SLIDER_NOTCH | SLIDER_NO_ARROWS},

    /* ADVANCED CONTROL 1 / 2 and their dead zone pages: one switch per page moves every axis together.
       The game keeps it on the page only, so it is not saved. */
    {"APP_CHECKBOX_CONTROL_JOYONESENLOCK", "~lock 0 Sensitivity", SET_CHECK, 0, 0, 1, 1, 0, 0, 0},
    {"APP_CHECKBOX_CONTROL_JOYONEDEADLOCK", "~lock 0 Dead Zone", SET_CHECK, 0, 0, 1, 1, 0, 0, 0},
    {"APP_CHECKBOX_CONTROL_JOYTWOSENLOCK", "~lock 1 Sensitivity", SET_CHECK, 0, 0, 1, 1, 0, 0, 0},
    {"APP_CHECKBOX_CONTROL_JOYTWODEADLOCK", "~lock 1 Dead Zone", SET_CHECK, 0, 0, 1, 1, 0, 0, 0},

    /* ADVANCED CONTROL 1 (PLR [ Game Options ], Basic Controls in the controller file). The game's CONTROLS lists
       Custom, Keyboard, then each DirectInput device; the Vita has one pad: Custom and "PS Vita" (spec 6.1). */
    {"APP_SPINBOX_GAMEOPT_BASICAUDIO", "Basic Audio", SET_LIST, "Custom|Low|Medium|High", 0, 0, 0, 3, 0, 0},
    {"APP_SPINBOX_GAMEOPT_BASICDISPLAY", "Basic Display", SET_LIST, "Custom|Basic|Normal|High|Ultra|Auto", 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_GAMEOPT_BASICCONTROLS", "Basic Controls", SET_LIST, g_basic_labels, 0, 0, 0, 0, 0, 0},
    /* PLR [ DRIVER ] (spec_menus_seance_options 13). */
    {"APP_SPINBOX_AICONTROLSDRIVER", "AI Controls Driver", SET_LIST, g_aicd_labels, 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_STARTINGDRIVER", "Starting Driver", SET_LIST, g_sd_labels, 0, 0, 0, 0, 0, 0},
    {"APP_SPINBOX_GAMEOPT_BASICRULES", "Basic Rules", SET_LIST, "Custom|Casual|Strict", 0, 0, 0, 2, 0, 0},
    {"APP_SPINBOX_GAMEOPT_DIFFICULTY", "Difficulty", SET_LIST, "Custom|Beginner|Novice|Intermediate|Professional|Veteran", 0, 0, 0, 3, 0, 0},

    /* REPLAY MINIMIZED (PLR [ Game Options ], spec_replay 1.1): RECORD REPLAYS is the toggle of Record Replays (its
       default depends on the installation in the game: 1 here); the instant replay goes by 1 s ("%d Seconds"); the
       fidelity reads Minimum to Full; hot laps Off / On, and follow Record Replays when the key is missing. */
    {"APP_TOGGLEBUTTON_REPLAY", "Record Replays", SET_LIST, k_onoff, 0, 0, 0, 1, 0, 0},
    {"APP_SPINBOX_REPLAY_INSTANTREPLAY_LENGTH", "Instant Replay Length", SET_RANGE, 0, 10, 180, 1, 20, "%.0f Seconds", 0},
    {"APP_SPINBOX_REPLAY_REPLAYFIDELITY", "Replay Fidelity", SET_LIST, "Minimum|Low|Medium|High|Full", 0, 0, 0, 4, 0, 0},
    {"APP_SPINBOX_REPLAY_RECORDHOTLAPS", "Record Hotlaps", SET_LIST, k_onoff, 0, 0, 0, 1, 0, "Record Replays"},
};

/* Older builds saved some widgets under names of their own; the game's key replaces them on load. */
static const struct {
    const char *old_key;
    const char *key;
    float scale;
} k_legacy[] = {
    {"Opponents", "QUICK Opponents", 1},
    {"Fuel Consumption Multiplier", "QUICK Fuel Consumption Multiplier", 1},
    {"Tire Wear Multiplier", "QUICK Tire Wear Multiplier", 1},
    {"Mechanical Failures", "QUICK Failure Rate", 1},
    {"Flag Rules", "QUICK Flag Rules", 1},
    {"RaceStartingTime", "QUICK RaceStartingTime", 1},
    {"RaceTimeScale", "QUICK RaceTimeScale", 1},
    {"Formation Lap", "QUICK Formation Lap", 1},
    {"Race Finish Criteria", "QUICK Race Finish Criteria", 1},
    {"Race Laps", "QUICK Race Laps", 1},
    {"Race Time", "QUICK Race Time", 1},
    {"Weather", "QUICK Weather", 1},
    {"Damage Multiplier", "QUICK Damage Multiplier", 1},
    {"AI Driver Strength", "QUICK AI Driver Strength", 1},
    {"Championship Opponents", "GAMEOPT_opponents", 1},
    {"Championship Fuel Mult", "GAMEOPT_fuel_mult", 1},
    {"Championship Tire Mult", "GAMEOPT_tire_mult", 1},
    {"Championship Finish Criteria", "GAMEOPT_race_finish_criteria", 1},
    {"Championship Race Laps", "GAMEOPT_race_laps", 1},
    {"Championship Race Time", "GAMEOPT_race_time", 1},
    {"Championship Starting Time", "RACECOND_race_starting_time", 1},
    {"Championship Time Scale", "RACECOND_race_timescale", 1},
    {"Championship Mech Fail", "MECHFAIL_rate", 1},
    {"Championship Flag Rules", "RACECOND_flag_rules", 1},
    {"Championship AI Strength", "GAMEOPT_ai_driverstrength", 1},
    {"Championship Damage", "GAMEOPT_damagemultiplier", 1},
    {"FFB Type", "FFB Device Type", 1},
    {"FFB Strength", "FFB Gain", 1},
    {"APP_SLIDER_GAMEOPT_JOYSTICKSENSXAXIS", "Axis [00, 00] Sensitivity", 0.01f},
};

/* The 26 per-mode options of the season block of the career file (spec_reglages E.0, E.3), in the order the game
   writes them: season key, player-file option, value of a new season (the QUICK registration default, the time scale
   1), 1 for a %f line. In a championship the race reads these (CHAMP) instead of the QUICK values. */
static const struct {
    const char *key;
    const char *plr;
    float def;
    int real;
} k_season[SEASON_KEYS] = {
    {"MECHFAIL_rate", "Failure Rate", 2, 0},
    {"RACECOND_reconnaissance", "Reconnaissance", 0, 0},
    {"RACECOND_walkthrough", "Grid Walkthrough", 1, 0},
    {"RACECOND_formation", "Formation Lap", 3, 0},
    {"RACECOND_safetycarcollision", "Safety Car Collidable", 1, 0},
    {"RACECOND_safetycar_thresh", "Safety Car Thresh", 1.0f, 1},
    {"RACECOND_flag_rules", "Flag Rules", 2, 0},
    {"RACECOND_blue_flags", "BlueFlags", 7, 0},
    {"RACECOND_weather", "Weather", 0, 0},
    {"RACECOND_timescaled_weather", "TimeScaledWeather", 1, 0},
    {"RACECOND_race_starting_time", "RaceStartingTime", 840, 0},
    {"RACECOND_race_timescale", "RaceTimeScale", 1, 0},
    {"RACECOND_private_qual", "PrivateQualifying", 2, 0},
    {"RACECOND_parc_ferme", "ParcFerme", 3, 0},
    {"GAMEOPT_ai_driverstrength", "AI Driver Strength", 95, 0},
    {"GAMEOPT_free_settings", "FreeSettings", -1, 0},
    {"GAMEOPT_damagemultiplier", "Damage Multiplier", 50, 0},
    {"GAMEOPT_race_finish_criteria", "Race Finish Criteria", 1, 0},
    {"GAMEOPT_race_laps", "Race Laps", 5, 0},
    {"GAMEOPT_race_time", "Race Time", 120, 0},
    {"GAMEOPT_race_length", "Race Length", 0.1f, 1},
    {"GAMEOPT_opponents", "Opponents", 9, 0},
    {"GAMEOPT_fuel_mult", "Fuel Consumption Multiplier", 1, 0},
    {"GAMEOPT_tire_mult", "Tire Wear Multiplier", 1, 0},
    {"GAMEOPT_speed_comp", "Speed Compensation", 0, 0},
    {"GAMEOPT_crash_recovery", "CrashRecovery", 3, 0},
};

/* Presets of BASIC PAGE (spec_menus_seance_options 6.1). DIFFICULTY 1..5 (Beginner .. Veteran) and RULES 1..2
   (Casual, Strict) rewrite these options; of the per-mode options the port writes the QUICK keys (and MULTI for
   Difficulty), the only ones the player file keeps. Strict is exactly the player file of the profile (spec 10.4). */
typedef struct PresetValue {
    const char *key;
    float v[5];
} PresetValue;

static const PresetValue k_difficulty[] = {
    {"Steering Help", {3, 2, 1, 0, 0}},
    {"Opposite Lock", {1, 1, 0, 0, 0}},
    {"Brake Help", {2, 1, 0, 0, 0}},
    {"Stability Control", {2, 2, 1, 0, 0}},
    {"Spin Recovery", {1, 1, 0, 0, 0}},
    {"Invulnerability", {1, 1, 1, 0, 0}},
    {"Shift Mode", {3, 3, 3, 3, 0}},
    {"Auto Clutch", {1, 1, 1, 1, 1}},
    {"Throttle Control", {3, 3, 2, 1, 0}},
    {"Antilock Brakes", {2, 2, 2, 1, 0}},
    {"Autopit", {1, 1, 0, 0, 0}},
    {"QUICK Damage Multiplier", {25, 25, 50, 75, 100}},
    {"MULTI Damage Multiplier", {25, 25, 50, 75, 100}},
    {"QUICK AI Driver Strength", {75, 85, 95, 100, 110}},
    {"MULTI AI Driver Strength", {75, 85, 95, 100, 110}},
    {"AI Realism", {0.25f, 0.25f, 0.25f, 0.25f, 0.5f}},
};

static const PresetValue k_rules[] = {
    {"QUICK Fuel Consumption Multiplier", {0, 1}},
    {"QUICK Tire Wear Multiplier", {0, 1}},
    {"QUICK Failure Rate", {0, 2}},
    {"QUICK Flag Rules", {1, 2}},
    {"QUICK Race Length", {0.05f, 0.5f}},
    {"QUICK Opponents", {9, 9}},
    {"Starting Pos", {0, 0}},
    {"Private Test Day", {1, 1}},
};

/* DISPLAY (sub_458600, spec_affichage_restes 3.1; it corrects spec_effets 14.1, whose Ultra gave Special FX 3): Basic,
   Normal, High, Ultra write these keys in this order (NAN: not written); Auto (5) is worked out from Config.ini's
   ObjDetail and TexDetail (display_preset_values). Each covered key changed by hand sets the preset back to Custom. */
static const PresetValue k_display[] = {
    {"Texture Detail", {0, 1, 2, 3, NAN}},
    {"Texture Filter", {NAN, NAN, NAN, 3, NAN}},
    {"Special FX", {1, 2, 3, 4, NAN}},
    {"In Car Dash", {0, 1, 1, 1, NAN}},
    {"Rearview", {0, 0, 1, 1, NAN}},
    {"Rearview Particles", {0, 0, 1, 1, NAN}},
    {"Track Detail", {0, 1, 2, 3, NAN}},
    {"Player Detail", {1, 2, 2, 3, NAN}},
    {"Opponent Detail", {0, 0, 1, 3, NAN}},
    {"Garage Detail", {0.3f, 0.4f, 0.5f, 0.7f, NAN}},
    {"Shadows", {1, 2, 3, 4, NAN}},
    {"Shadow Blur", {NAN, NAN, NAN, 1, NAN}},
    {"Pitcrew Detail", {0, 0, 1, 2, NAN}},
    {"Max Headlights", {1, 5, 12, 256, NAN}},
    {"Headlights On Cars", {0, 0, 1, 1, NAN}},
    {"Max Visible Vehicles", {9, 12, 16, 30, NAN}},
    /* Basic, Normal and High make the interface lighter, Ultra leaves it (spec_pc_video 5.2, 9.11). */
    {"Low Detail UI", {1, 1, 1, NAN, NAN}},
};
#define DISPLAY_KEYS ((int)(sizeof(k_display) / sizeof(k_display[0])))

/* AUDIO (sub_458C20, spec_son 6): Low, Medium, High set Maximum Effects to 12, 14, 16 and Sound Detail to 0, 1, 2
   (a key the game writes and never reads). */
static const PresetValue k_audio[] = {
    {"Maximum Effects", {12, 14, 16, NAN, NAN}},
    {"Sound Detail", {0, 1, 2, NAN, NAN}},
};

/* key, the options it covers (a hand change sets it back to Custom), 1 when a level rewrites them. Basic Controls is
   applied by the controls (controls_reset_defaults) and set back to Custom by a binding changed by hand. */
static const struct {
    const char *key;
    const PresetValue *values;
    int count;
    int rewrites;
} k_presets[] = {
    {"Difficulty", k_difficulty, (int)(sizeof(k_difficulty) / sizeof(k_difficulty[0])), 1},
    {"Basic Rules", k_rules, (int)(sizeof(k_rules) / sizeof(k_rules[0])), 1},
    {"Basic Display", k_display, (int)(sizeof(k_display) / sizeof(k_display[0])), 1},
    {"Basic Audio", k_audio, (int)(sizeof(k_audio) / sizeof(k_audio[0])), 1},
    {"Basic Controls", 0, 0, 0},
};
#define PRESET_COUNT ((int)(sizeof(k_presets) / sizeof(k_presets[0])))

static int g_champ;
static int g_multi;
static void (*g_season_changed)(void);

static int season_index(const char *key) {
    int i;
    for (i = 0; i < SEASON_KEYS; i++) {
        if (strcasecmp(k_season[i].key, key) == 0) return i;
    }
    return -1;
}

static int season_of_plr(const char *name) {
    int i;
    for (i = 0; i < SEASON_KEYS; i++) {
        if (strcasecmp(k_season[i].plr, name) == 0) return i;
    }
    return -1;
}

static Value g_values[VALUES];
static int g_value_count;
static short g_hash[HASH]; /* index + 1 into g_values, 0 = empty */
static Text g_texts[STRINGS];
static int g_text_count;
static SettingDef g_generic[GENERIC];
static char g_generic_names[GENERIC][80];
static int g_generic_count;
static SettingDef g_joy[JOY_DEFS];
static char g_joy_kinds[JOY_DEFS][48];
static char g_joy_keys[JOY_DEFS][32];
static int g_joy_ready;
static char g_path[PATH_CAP];

static unsigned key_hash(const char *key) {
    unsigned h = 2166136261u;
    for (; *key; key++) {
        h = (h ^ (unsigned)tolower((unsigned char)*key)) * 16777619u;
    }
    return h;
}

static Value *value_slot(const char *key, int create) {
    unsigned i = key_hash(key) & (HASH - 1);
    while (g_hash[i]) {
        Value *v = &g_values[g_hash[i] - 1];
        if (strcasecmp(v->key, key) == 0) {
            return v;
        }
        i = (i + 1) & (HASH - 1);
    }
    if (!create || g_value_count >= VALUES) {
        return 0;
    }
    str_copy(g_values[g_value_count].key, sizeof(g_values[0].key), key);
    g_values[g_value_count].value = 0;
    g_values[g_value_count].kept = 0;
    g_values[g_value_count].port = 0;
    g_values[g_value_count].own = 0;
    g_values[g_value_count].legacy = 0;
    g_values[g_value_count].ctrl = 0;
    g_hash[i] = (short)(g_value_count + 1);
    return &g_values[g_value_count++];
}

static Text *text_slot(const char *key, int create) {
    int i;
    for (i = 0; i < g_text_count; i++) {
        if (strcasecmp(g_texts[i].key, key) == 0) {
            return &g_texts[i];
        }
    }
    if (!create || g_text_count >= STRINGS) {
        return 0;
    }
    memset(&g_texts[g_text_count], 0, sizeof(g_texts[0]));
    str_copy(g_texts[g_text_count].key, sizeof(g_texts[0].key), key);
    return &g_texts[g_text_count++];
}

/* A key of the port's choices (port.h: the keys port_key names, "~Occlusion Culling"...). A player writes such a key in
   the profile's rfvita_options.ini by hand (the manual advises it on the Vita); a save keeps it as it was read. */
static int port_choice_key(const char *key) {
    int c;
    if (key[0] != '~') return 0;
    for (c = 0; c < PORT_CHOICES; c++) {
        if (strcasecmp(port_key((PortChoice)c), key) == 0) return 1;
    }
    return 0;
}

/* A number of rfvita_options.ini: %g when it reads back the same, else every digit a float has. */
static void number_text(float v, char *out, size_t cap) {
    snprintf(out, cap, "%g", (double)v);
    if ((float)atof(out) != v) snprintf(out, cap, "%.9g", (double)v);
}

static int g_parsing_ctrl; /* the controller file is being read */
static int g_parsing_under; /* a value set from rfvita_options.ini (own) is not replaced (PS Vita.ini read after it) */
static char g_player[64];   /* the profile settings_load read */
static int (*g_ctrl_save)(const char *player);

/* Accepts .plr / controller lines: Key="value" // comment, inside any [ SECTION ]. Numbers go to the value
   table; quoted text is kept only when keep_text is set (the player file, not the controller bindings).
   own marks the port's own file: its values are saved again and old port-only keys are renamed. */
static void parse_values(const char *text, int keep_text, int own) {
    const char *line = text;
    while (line && *line) {
        const char *end = strchr(line, '\n');
        const char *eq = strchr(line, '=');
        if (eq && (!end || eq < end) && line[0] != '[' && line[0] != '/') {
            char key[48];
            size_t n = (size_t)(eq - line);
            const char *v = eq + 1;
            int quoted;
            if (n >= sizeof(key)) n = sizeof(key) - 1;
            memcpy(key, line, n);
            key[n] = 0;
            str_trim(key);
            while (*v == ' ') v++;
            quoted = *v == '"';
            if (quoted) v++;
            if (key[0] && (isdigit((unsigned char)*v) || *v == '-' || *v == '.')) {
                float scale = 1;
                int legacy = 0;
                Value *slot;
                size_t k;
                if (own) {
                    for (k = 0; k < sizeof(k_legacy) / sizeof(k_legacy[0]); k++) {
                        if (strcasecmp(key, k_legacy[k].old_key) == 0) {
                            str_copy(key, sizeof(key), k_legacy[k].key);
                            scale = k_legacy[k].scale;
                            legacy = 1;
                            break;
                        }
                    }
                }
                slot = value_slot(key, 1);
                if (slot && g_parsing_under && slot->own) slot = 0;
                if (slot && !(own && slot->legacy && !legacy)) {
                    slot->value = slot->kept = (float)atof(v) * scale;
                    slot->own = slot->own || own;
                    if (own && port_choice_key(key)) slot->port = 1;
                    slot->legacy = (unsigned char)legacy;
                    slot->ctrl = (unsigned char)(slot->ctrl || g_parsing_ctrl);
                }
            } else if (key[0] && quoted && keep_text) {
                Text *t = text_slot(key, 1);
                if (t) {
                    size_t len = 0;
                    while (v[len] && v[len] != '"' && v[len] != '\r' && v[len] != '\n' && len + 1 < sizeof(t->value)) {
                        len++;
                    }
                    memcpy(t->value, v, len);
                    t->value[len] = 0;
                    t->own = t->own || own;
                }
            }
        }
        line = end ? end + 1 : 0;
    }
}

static void load_into(const char *path, int keep_text, int own) {
    uint8_t *data = 0;
    size_t size = 0, k;
    if (read_file(path, &data, &size)) {
        /* The game's first controller files (gMa1.000f, 2005: AZ Keyboard.ini, LogitechDFP360Degrees.ini, the WingMan
           ones, and a profile's file made from one) have zero bytes in their header line; the game reads them line by
           line, past them. Read as blanks: as a string, the text would end there and none of the file's keys (force
           feedback, the axes' Center, Keyboard Flags...) would be read (controls.c's read_bindings does the same). */
        data = xrealloc(data, size + 1);
        for (k = 0; k < size; k++) {
            if (!data[k]) data[k] = ' ';
        }
        data[size] = 0;
        parse_values((char *)data, keep_text, own);
        free(data);
    }
}

/* Keys of the controller file (Current Control File) the menus set: they are not the player file's. */
static int controller_key(const char *key) {
    static const char *const exact[] = {"Speed Sensitive Steering", "Steer Ratio Speed", "Auto Reverse", "Basic Controls",
                                        "Steering Wheel Range"};
    size_t i;
    if (strncmp(key, "Axis [", 6) == 0 || strncmp(key, "Keyboard ", 9) == 0 || strncmp(key, "FFB ", 4) == 0) return 1;
    for (i = 0; i < sizeof(exact) / sizeof(exact[0]); i++) {
        if (strcasecmp(key, exact[i]) == 0) return 1;
    }
    return 0;
}

/* A key of the path's controller file: one the menus set there, or one read from it. */
static int ctrl_value(const Value *v) {
    return v->key[0] != '~' && (v->ctrl || controller_key(v->key));
}

/* A value the game keeps in the player file: written there (the profile's PLR, line by line) rather than in the
   port's rfvita_options.ini. Not: the port's own keys ('~', gizmo names), the controller file's, the season keys
   (career file). */
static int plr_key(const char *key, int ctrl) {
    if (!profile_current()[0] || !key[0] || key[0] == '~' || ctrl || controller_key(key) || strncmp(key, "APP_", 4) == 0) return 0;
    return season_index(key) < 0;
}

/* The section of a text key the player file may lack. */
static const char *text_section(const char *key) {
    static const char *const driver[] = {"Helmet", "Nationality", "Birth Date", "Location", "Game Description", "Season", "Team",
                                         "Vehicle File", "Original Driver"};
    size_t i;
    for (i = 0; i < sizeof(driver) / sizeof(driver[0]); i++) {
        if (strcasecmp(key, driver[i]) == 0) return "DRIVER";
    }
    return 0;
}

/* Values of rfvita_options.ini that are player-file keys go to the PLR (the values of older builds, which the menu
   changed): the file keeps the port's own keys only. The values in use do not change. */
static int migrate_to_plr(void) {
    int i, moved = 0;
    for (i = 0; i < g_value_count; i++) {
        Value *v = &g_values[i];
        if (v->own && plr_key(v->key, v->ctrl) && profile_has_key(v->key)) {
            char text[48];
            float plr;
            profile_get(v->key, text, sizeof(text));
            plr = (float)atof(text);
            /* Older builds wrote 6 significant digits ("1.67117e+07" for 16711680): a value that only differs by that
               rounding keeps the player file's. */
            if (fabsf(plr - v->kept) <= 1.0e-5f * (fabsf(plr) > 1.0f ? fabsf(plr) : 1.0f)) v->value = v->kept = plr;
            else profile_set_number(0, v->key, v->kept);
            v->own = 0;
            moved++;
        }
    }
    for (i = 0; i < g_text_count; i++) {
        Text *t = &g_texts[i];
        if (t->own && plr_key(t->key, 0) && profile_has_key(t->key)) {
            profile_set_text(text_section(t->key), t->key, t->value);
            t->own = 0;
            moved++;
        }
    }
    return moved;
}

void settings_load(const char *root, const char *player) {
    char dir[PATH_CAP];
    char path[PATH_CAP];
    char name[160];
    const char *control;
    g_value_count = 0;
    g_text_count = 0;
    g_path[0] = 0;
    memset(g_hash, 0, sizeof(g_hash));
    str_copy(g_player, sizeof(g_player), player ? player : "");
    if (!player || !player[0]) {
        /* No profile yet (first start): the game's defaults, nothing saved until one is created. */
        return;
    }
    snprintf(dir, sizeof(dir), "%s/UserData/%s", plat_own_root(root), player);
    snprintf(name, sizeof(name), "%s.plr", player);
    if (find_ci(dir, name, path, sizeof(path))) {
        load_into(path, 1, 0);
    }
    /* [ Controls ] Current Control File names the controller file of the profile (keyboard and joystick
       rates, dead zones, force feedback, Auto Reverse, Steering Wheel Range). */
    control = settings_string("Current Control File", "Controller");
    snprintf(name, sizeof(name), "%s.ini", control[0] ? control : "Controller");
    if (find_ci(dir, name, path, sizeof(path))) {
        g_parsing_ctrl = 1;
        load_into(path, 0, 0);
        g_parsing_ctrl = 0;
    }
    snprintf(g_path, sizeof(g_path), "%s/rfvita_options.ini", dir);
    load_into(g_path, 1, 1);
    str_copy(g_weather_labels, sizeof(g_weather_labels), port_on(PORT_VARIABLE_WEATHER) ? WEATHER_GAME "|Variable" : WEATHER_GAME);
    if (port_on(PORT_VITA_PAD_BINDINGS)) {
        /* The Vita's path: its controller file is PS Vita.ini (one for every profile), read over the profile's own; a
           controller key still in rfvita_options.ini (older builds) wins, and goes to PS Vita.ini at the next save. */
        controls_vita_file(root, path, sizeof(path));
        g_parsing_ctrl = 1;
        g_parsing_under = 1;
        load_into(path, 0, 0);
        g_parsing_under = 0;
        g_parsing_ctrl = 0;
    }
    if (migrate_to_plr()) {
        profile_save();
        settings_save();
    }
}

/* The player file's keys go to the profile's PLR (profile_set_*: the line's value replaced, nothing else touched);
   the controller file's go to the path's controller file, as the game writes them there (sub_45C3B0 saves it with the
   player file): controls.c's hook (settings_on_controller_save) writes them, or, when it cannot now, they stay in
   rfvita_options.ini. rfvita_options.ini keeps the port's own keys, and is removed when it has none: the port's choices
   read from it (a player's own lines, "~Occlusion Culling" on the Vita) as they were read, the menus' own '~' values
   (~lock, ~max, ~min) never. Every value written is the one read or set in the menus, never a test word's
   (settings_test_value: this run only). */
void settings_save(void) {
    char *text;
    size_t n = 0;
    int i, pending = 0;
    if (!g_path[0]) {
        return;
    }
    for (i = 0; i < g_value_count && !pending; i++) pending = g_values[i].own && ctrl_value(&g_values[i]) && season_index(g_values[i].key) < 0;
    if (pending && g_ctrl_save && g_ctrl_save(g_player)) {
        for (i = 0; i < g_value_count; i++) {
            Value *v = &g_values[i];
            if (v->own && ctrl_value(v) && season_index(v->key) < 0) {
                v->own = 0;
                v->ctrl = 1;
            }
        }
    }
    text = xmalloc((size_t)g_value_count * 72 + (size_t)g_text_count * 184 + 16);
    for (i = 0; i < g_value_count; i++) {
        Value *v = &g_values[i];
        char num[32];
        /* Season keys live in the career file, not here. */
        if ((v->key[0] == '~' && !v->port) || !v->own || season_index(v->key) >= 0) {
            continue;
        }
        if (plr_key(v->key, v->ctrl)) {
            profile_set_number(0, v->key, v->kept);
            v->own = 0;
            continue;
        }
        number_text(v->kept, num, sizeof(num));
        n += (size_t)sprintf(text + n, "%s=\"%s\"\n", v->key, num);
    }
    for (i = 0; i < g_text_count; i++) {
        Text *t = &g_texts[i];
        if (!t->own) continue;
        if (plr_key(t->key, 0)) {
            profile_set_text(text_section(t->key), t->key, t->value);
            t->own = 0;
            continue;
        }
        n += (size_t)sprintf(text + n, "%s=\"%s\"\n", t->key, t->value);
    }
    profile_save();
    if (n) write_file(g_path, text, n);
    else plat_remove(g_path);
    free(text);
}

/* Controller 1 and 2 sliders: Axis [cc, aa] of the controller file, aa = X Y Z RX RY RZ S0 S1. */
static const char *const k_axes[8] = {"X", "Y", "Z", "RX", "RY", "RZ", "S0", "S1"};

static void joy_build(void) {
    int c, s, a, n = 0;
    for (c = 0; c < 2; c++) {
        for (s = 0; s < 2; s++) {
            for (a = 0; a < 8; a++, n++) {
                SettingDef *def = &g_joy[n];
                snprintf(g_joy_kinds[n], sizeof(g_joy_kinds[0]), "APP_SLIDER_GAMEOPT_JOYSTICK%s%s%sAXIS", c ? "2" : "",
                         s ? "DEAD" : "SENS", k_axes[a]);
                snprintf(g_joy_keys[n], sizeof(g_joy_keys[0]), "Axis [%02d, %02d] %s", c, a, s ? "Dead Zone" : "Sensitivity");
                memset(def, 0, sizeof(*def));
                def->kind = g_joy_kinds[n];
                def->key = g_joy_keys[n];
                def->type = SET_SLIDER;
                def->max = 1;
                def->step = 0.01f;
                def->def = s ? 0.0f : 0.5f;
            }
        }
    }
    g_joy_ready = 1;
}

const SettingDef *settings_find(const char *kind) {
    size_t i;
    int g;
    for (i = 0; i < sizeof(k_defs) / sizeof(k_defs[0]); i++) {
        if (strcasecmp(k_defs[i].kind, kind) == 0) {
            return &k_defs[i];
        }
    }
    if (strncasecmp(kind, "APP_SLIDER_GAMEOPT_JOYSTICK", 27) == 0) {
        if (!g_joy_ready) joy_build();
        for (g = 0; g < JOY_DEFS; g++) {
            if (strcasecmp(g_joy_kinds[g], kind) == 0) {
                return &g_joy[g];
            }
        }
    }
    for (g = 0; g < g_generic_count; g++) {
        if (strcasecmp(g_generic_names[g], kind) == 0) {
            return &g_generic[g];
        }
    }
    if ((strncmp(kind, "APP_SLIDER_", 11) == 0 || strncmp(kind, "APP_CHECKBOX_", 13) == 0) && g_generic_count < GENERIC) {
        SettingDef *def = &g_generic[g_generic_count];
        str_copy(g_generic_names[g_generic_count], sizeof(g_generic_names[0]), kind);
        memset(def, 0, sizeof(*def));
        def->kind = g_generic_names[g_generic_count];
        def->key = g_generic_names[g_generic_count];
        if (kind[4] == 'S') {
            def->type = SET_SLIDER;
            def->max = 100;
            def->step = 1;
            def->def = 50;
            def->format = "%.0f%%";
            def->slider = SLIDER_INT;
        } else {
            def->type = SET_CHECK;
            def->max = 1;
            def->step = 1;
        }
        g_generic_count++;
        return def;
    }
    return 0;
}

static int label_count(const char *labels) {
    int n = 1;
    for (; labels && *labels; labels++) {
        n += *labels == '|';
    }
    return labels ? n : 0;
}

static float limit_of(const SettingDef *def) {
    char key[64];
    snprintf(key, sizeof(key), "~max %s", def->key);
    return settings_value(key, def->max);
}

/* The lower bound settings_floor gave the option, NAN without. */
static float floor_of(const SettingDef *def) {
    char key[64];
    Value *slot;
    snprintf(key, sizeof(key), "~min %s", def->key);
    slot = value_slot(key, 0);
    return slot ? slot->value : NAN;
}

static float raw_value(const char *key) {
    Value *slot = value_slot(key, 0);
    return slot ? slot->value : NAN;
}

int settings_pitcrew_detail(void) {
    if (port_on(PORT_PIT_CREW_FULL_DETAIL)) return 2;
    return (int)settings_value("Pitcrew Detail", 1.0f);
}

int settings_texture_skip(void) {
    int level = (int)settings_value("Texture Detail", 3.0f);
    if (level < 0) level = 0;
    return level > 3 ? SETTINGS_SKIP_ALL : 3 - level;
}

float settings_value(const char *key, float fallback) {
    char quick[64];
    float v = raw_value(key);
    if (!isnan(v)) {
        return v;
    }
    if (strncmp(key, "APP_", 4) == 0) {
        const SettingDef *def = settings_find(key);
        if (def && def->key != def->kind) {
            float x = settings_get(def);
            return def->type == SET_SLIDER && def->max <= 1.0f ? x * 100.0f : x;
        }
        return fallback;
    }
    if (key[0] != '~' && strncmp(key, "QUICK ", 6) != 0 && strncmp(key, "MULTI ", 6) != 0) {
        /* The current value of a per-mode option: the season's in a championship, QUICK otherwise. */
        int k = g_champ ? season_of_plr(key) : -1;
        if (k >= 0) {
            v = raw_value(k_season[k].key);
            return isnan(v) ? k_season[k].def : v;
        }
        snprintf(quick, sizeof(quick), "%s %s", g_multi ? "MULTI" : "QUICK", key);
        v = raw_value(quick);
        if (!isnan(v)) {
            return v;
        }
    }
    return fallback;
}

void settings_champ(int on) {
    g_champ = on != 0;
}

void settings_multi(int on) {
    g_multi = on != 0;
}

int settings_is_champ(void) {
    return g_champ;
}

const char *settings_season_key(int index, int *real) {
    if (index < 0 || index >= SEASON_KEYS) return 0;
    if (real) *real = k_season[index].real;
    return k_season[index].key;
}

float settings_season_default(int index) {
    return index >= 0 && index < SEASON_KEYS ? k_season[index].def : 0;
}

float settings_season_value(int index) {
    float v;
    if (index < 0 || index >= SEASON_KEYS) return 0;
    v = raw_value(k_season[index].key);
    return isnan(v) ? k_season[index].def : v;
}

void settings_season_fill(const float *values, const unsigned char *have) {
    int i;
    for (i = 0; i < SEASON_KEYS; i++) {
        Value *slot = value_slot(k_season[i].key, 1);
        if (slot) {
            slot->value = slot->kept = values && have && have[i] ? values[i] : k_season[i].def;
            slot->own = 0;
        }
    }
}

void settings_on_season_change(void (*fn)(void)) {
    g_season_changed = fn;
}

void settings_limit(const char *key, float max) {
    char name[64];
    Value *slot;
    snprintf(name, sizeof(name), "~max %s", key);
    slot = value_slot(name, 1);
    if (slot) {
        slot->value = max;
    }
}

void settings_floor(const char *key, float min) {
    char name[64];
    Value *slot;
    snprintf(name, sizeof(name), "~min %s", key);
    slot = value_slot(name, 1);
    if (slot) {
        slot->value = min;
    }
}

/* The second file of the settings: Multiplayer.ini (net.c), for the options of k_mp_file. */
static float (*g_mp_get)(const char *key, float fallback);
static void (*g_mp_set)(const char *key, float value);

void settings_on_mp_file(float (*get)(const char *key, float fallback), void (*set)(const char *key, float value)) {
    g_mp_get = get;
    g_mp_set = set;
}

float settings_get(const SettingDef *def) {
    int mp = def->fallback == k_mp_file;
    float v = mp ? (g_mp_get ? g_mp_get(def->key, def->def) : def->def) : raw_value(def->key);
    float hi = def->type == SET_LIST ? (float)(label_count(def->labels) - 1) : limit_of(def);
    if (mp) {
        if (isnan(v)) v = def->def;
        if (v < def->min) v = def->min;
        if (v > hi) v = hi;
        return v;
    }
    if (isnan(v) && def->fallback) {
        v = raw_value(def->fallback);
    }
    if (isnan(v)) {
        v = def->def;
    }
    {
        /* A lower bound of the game's (settings_floor) is tried first, then the upper one, as sub_4D9BA0 does. */
        float lo = floor_of(def);
        if (!isnan(lo) && v < lo) return lo;
    }
    if (v < def->min) v = def->min;
    if (v > hi) v = hi;
    return v;
}

static void store(const char *key, float value) {
    Value *slot = value_slot(key, 1);
    if (slot) {
        slot->value = slot->kept = value;
        slot->own = 1;
    }
}

/* With the page's lock ticked, an axis slider moves the eight axes of that controller together. */
static int axis_group(const SettingDef *def, char *lock, size_t cap) {
    int c, a;
    char what[16];
    if (strncmp(def->key, "Axis [", 6) != 0 || sscanf(def->key, "Axis [%d, %d] %15[A-Za-z ]", &c, &a, what) != 3) {
        return -1;
    }
    snprintf(lock, cap, "~lock %d %s", c, what);
    return c;
}

static int preset_index(const char *key) {
    int p;
    for (p = 0; p < PRESET_COUNT; p++) {
        if (strcasecmp(k_presets[p].key, key) == 0) return p;
    }
    return -1;
}

/* The preset whose options include this key, -1 when none does. */
static int preset_covering(const char *key) {
    int p, i;
    for (p = 0; p < PRESET_COUNT; p++) {
        for (i = 0; i < k_presets[p].count; i++) {
            if (strcasecmp(k_presets[p].values[i].key, key) == 0) return p;
        }
    }
    return -1;
}

void settings_set(const SettingDef *def, float value) {
    char lock[48];
    int c, p;
    if (def->fallback == k_mp_file) {
        /* A server option of the rules page: Multiplayer.ini's value (written with the profile, sub_45C600). */
        float hi = def->type == SET_LIST ? (float)(label_count(def->labels) - 1) : limit_of(def);
        if (value < def->min) value = def->min;
        if (value > hi) value = hi;
        if (g_mp_set) g_mp_set(def->key, (float)(int)value);
        return;
    }
    store(def->key, value);
    store(def->key, settings_get(def));
    if (strcmp(def->key, SETTINGS_FFB_STRENGTH) == 0) {
        settings_ffb_strength_apply();
        return;
    }
    /* An option of a preset changed by hand sets that preset back to Custom (spec_menus_seance_options 6.1). */
    p = preset_covering(def->key);
    if (p >= 0) store(k_presets[p].key, 0);
    if (season_index(def->key) >= 0) {
        /* A championship option goes to the season block of the career file (saved there), not to rfvita_options.ini. */
        Value *slot = value_slot(def->key, 0);
        if (slot) slot->own = 0;
        if (g_season_changed) g_season_changed();
        return;
    }
    /* The HUD option is On (7) or Off (0) and sets the stats bar, tachometer and MFD keys with it (spec_hud 3). */
    if (strcmp(def->key, "HUD") == 0) {
        int on = settings_get(def) > 0.5f;
        store("HUD", on ? 7.0f : 0.0f);
        store("HUD Race Stats", (float)on);
        store("HUD Tachometer", (float)on);
        store("HUD MFD", (float)on);
    }
    c = axis_group(def, lock, sizeof(lock));
    if (c >= 0 && settings_value(lock, 0) > 0.5f) {
        const char *what = strchr(def->key, ']') + 2;
        float v = settings_get(def);
        int a;
        for (a = 0; a < 8; a++) {
            char key[48];
            snprintf(key, sizeof(key), "Axis [%02d, %02d] %s", c, a, what);
            store(key, v);
        }
    }
    settings_save();
}

/* The force feedback strength slider (spec_pc_entrees 18). Its value is the page's, never a key of a file: read at the
   page's entry (sub_4DF0C0) as FFB Gain with the sign of FFB steer force input max (0 when input max is 0), FFB Gain
   within its bounds 0..1 as the reading of the controller file leaves it. */
void settings_ffb_strength_load(void) {
    float gain = settings_value("FFB Gain", 1.0f), in = settings_value("FFB steer force input max", 11500.0f);
    if (!(gain >= 0)) gain = 0;
    if (gain > 1) gain = 1;
    settings_test_value(SETTINGS_FFB_STRENGTH, in > 0 ? gain : in < 0 ? -gain : 0.0f);
}

static int store_if(const char *key, float now, float want) {
    if (now == want) return 0;
    store(key, want);
    return 1;
}

/* Every frame the slider is shown, and when it moves (sub_4DF100): FFB Gain = |value| within its bounds 0..1; FFB steer
   force input max made negative under 0 and positive over 0 (left alone at 0, and when it is 0); FFB rumble strip pull
   factor -|pull| under 0, +|pull| otherwise (0 included). A key the file lacks counts as the exe's default (sub_4A0310:
   1.0, 11,500, 1.5). Only the keys that change are written (the game sets all three each frame, mostly to the values
   they already have). */
void settings_ffb_strength_apply(void) {
    float v = raw_value(SETTINGS_FFB_STRENGTH);
    float gain, in, pull, gain0, in0, pull0;
    int changed = 0;
    if (isnan(v)) {
        settings_ffb_strength_load();
        v = raw_value(SETTINGS_FFB_STRENGTH);
    }
    gain0 = settings_value("FFB Gain", 1.0f);
    in0 = settings_value("FFB steer force input max", 11500.0f);
    pull0 = settings_value("FFB rumble strip pull factor", 1.5f);
    gain = fabsf(v);
    if (gain > 1) gain = 1;
    in = (v < 0 && in0 > 0) || (v > 0 && in0 < 0) ? -in0 : in0;
    pull = v < 0 ? -fabsf(pull0) : fabsf(pull0);
    changed |= store_if("FFB Gain", gain0, gain);
    changed |= store_if("FFB steer force input max", in0, in);
    changed |= store_if("FFB rumble strip pull factor", pull0, pull);
    if (changed) settings_save();
}

/* Port tool (test words): a value in use for this run only, never saved: not marked as the player's, and a key read
   from a file or set in the menus keeps that value for the saves (Value.kept). */
float settings_raw(const char *key) {
    return raw_value(key);
}

void settings_test_value(const char *key, float value) {
    Value *slot = value_slot(key, 1);
    if (slot) slot->value = value;
}

void settings_driver_labels(const char (*names)[64], int n) {
    static const char *const bits[16] = {"None", "Driver 1", "Driver 2", "Drivers 1, 2", "Driver 3", "Drivers 1, 3", "Drivers 2, 3",
                                         "Drivers 1, 2, 3", "Driver 4", "Drivers 1, 4", "Drivers 2, 4", "Drivers 1, 2, 4",
                                         "Drivers 3, 4", "Drivers 1, 3, 4", "Drivers 2, 3, 4", "Drivers 1, 2, 3, 4"};
    int k, count = n > 3 ? 16 : n > 2 ? 8 : n > 1 ? 4 : 2;
    g_aicd_labels[0] = g_sd_labels[0] = 0;
    for (k = 0; k < count; k++) {
        if (k) strncat(g_aicd_labels, "|", sizeof(g_aicd_labels) - strlen(g_aicd_labels) - 1);
        strncat(g_aicd_labels, bits[k], sizeof(g_aicd_labels) - strlen(g_aicd_labels) - 1);
    }
    for (k = 0; k < n && k < 4 && names[k][0]; k++) {
        char item[80];
        snprintf(item, sizeof(item), "%sDriver %d: %s", k ? "|" : "", k + 1, names[k]);
        strncat(g_sd_labels, item, sizeof(g_sd_labels) - strlen(g_sd_labels) - 1);
    }
}
void settings_basic_labels(const char *labels) {
    str_copy(g_basic_labels, sizeof(g_basic_labels), labels ? labels : BASIC_VITA);
}

void settings_put(const char *key, float value) {
    store(key, value);
    settings_save();
}

void settings_store(const char *key, float value) {
    store(key, value);
}

void settings_put_port(const char *key, float value) {
    Value *slot;
    if (!port_choice_key(key) || !(slot = value_slot(key, 1))) return;
    slot->value = slot->kept = value;
    slot->own = 1;
    slot->port = 1;
    settings_save();
}

void settings_on_controller_save(int (*fn)(const char *player)) {
    g_ctrl_save = fn;
}

int settings_controller_next(int *it, const char **key, float *value) {
    while (*it >= 0 && *it < g_value_count) {
        Value *v = &g_values[(*it)++];
        if (v->own && ctrl_value(v) && season_index(v->key) < 0) {
            *key = v->key;
            *value = v->kept;
            return 1;
        }
    }
    return 0;
}

void settings_controller_flush(void) {
    int i;
    for (i = 0; i < g_value_count; i++) {
        if (g_values[i].own && ctrl_value(&g_values[i]) && season_index(g_values[i].key) < 0) {
            settings_save();
            return;
        }
    }
}

/* The DISPLAY preset's values for level v (1..5), the keys of k_display in order (NAN: not written). Auto (5, sub_458600
   with the kept value only): the level max(min(ObjDetail + 1, TexDetail + 1), 3) (5 and more write nothing: Auto is
   applied only with the kept value, and no level past 5 exists), then Texture Detail = TexDetail, Track
   Detail = Player Detail = ObjDetail, Opponent Detail = Pitcrew Detail = max(ObjDetail - 1, 0), each within its key's
   bounds (0..4, 0..3, 0..3, 0..3, 0..2: the game writes through them). */
static float bounded(int x, int hi) {
    return (float)(x < 0 ? 0 : x > hi ? hi : x);
}

static void display_preset_values(int v, int obj_detail, int tex_detail, float *out) {
    int i, level = v;
    if (v == 5) {
        level = obj_detail + 1 < tex_detail + 1 ? obj_detail + 1 : tex_detail + 1;
        if (level <= 3) level = 3;
    }
    for (i = 0; i < DISPLAY_KEYS; i++) out[i] = level >= 1 && level <= 4 ? k_display[i].v[level - 1] : NAN;
    if (v == 5) {
        int less = obj_detail - 1 > 0 ? obj_detail - 1 : 0;
        for (i = 0; i < DISPLAY_KEYS; i++) {
            const char *k = k_display[i].key;
            if (strcmp(k, "Texture Detail") == 0) out[i] = bounded(tex_detail, 4);
            else if (strcmp(k, "Track Detail") == 0 || strcmp(k, "Player Detail") == 0) out[i] = bounded(obj_detail, 3);
            else if (strcmp(k, "Opponent Detail") == 0) out[i] = bounded(less, 3);
            else if (strcmp(k, "Pitcrew Detail") == 0) out[i] = bounded(less, 2);
        }
    }
}

/* The kept DISPLAY preset written again (sub_458600 called with the kept value); 1 when a key changed. */
static int display_preset_apply(int obj_detail, int tex_detail) {
    float values[DISPLAY_KEYS];
    int v = (int)settings_value("Basic Display", 2.0f), i, changed = 0;
    if (v < 1 || v > 5) return 0;
    display_preset_values(v, obj_detail, tex_detail, values);
    for (i = 0; i < DISPLAY_KEYS; i++) {
        if (isnan(values[i])) continue;
        if (settings_value(k_display[i].key, NAN) != values[i]) changed = 1;
        store(k_display[i].key, values[i]);
    }
    return changed;
}

void settings_display_preset_frame(int obj_detail, int tex_detail) {
    if (display_preset_apply(obj_detail, tex_detail)) settings_save();
}

void settings_display_preset_test(void (*log)(const char *line)) {
    static const int pairs[6][2] = {{1, 1}, {0, 0}, {2, 2}, {3, 1}, {3, 3}, {5, 9}};
    char line[600];
    int v, p, i;
    for (v = 1; v <= 5 + 5; v++) {
        float values[DISPLAY_KEYS];
        size_t n;
        int obj = v <= 5 ? 1 : pairs[v - 5][0], tex = v <= 5 ? 1 : pairs[v - 5][1];
        p = v <= 5 ? v : 5;
        display_preset_values(p, obj, tex, values);
        n = (size_t)snprintf(line, sizeof(line), "presettest: Basic Display %d (ObjDetail %d, TexDetail %d):", p, obj, tex);
        for (i = 0; i < DISPLAY_KEYS && n < sizeof(line); i++) {
            if (isnan(values[i])) n += (size_t)snprintf(line + n, sizeof(line) - n, " %s -", k_display[i].key);
            else n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %g", k_display[i].key, (double)values[i]);
        }
        if (log) log(line);
    }
}

void settings_new_profile_presets(int obj_detail, int tex_detail) {
    int p, i;
    /* A preset of DISPLAY other than Custom becomes Ultra, then each preset is written again with its kept value, in the
       game's order: Difficulty, Basic Rules, DISPLAY (Auto by its rule), Basic Audio (sub_459800). */
    if (settings_value("Basic Display", 2.0f) > 0.0f) store("Basic Display", 4.0f);
    for (p = 0; p < PRESET_COUNT; p++) {
        int v;
        if (!k_presets[p].rewrites) continue;
        if (k_presets[p].values == k_display) {
            display_preset_apply(obj_detail, tex_detail);
            continue;
        }
        v = (int)settings_value(k_presets[p].key, 0.0f);
        for (i = 0; v >= 1 && v <= 5 && i < k_presets[p].count; i++) {
            if (isnan(k_presets[p].values[i].v[v - 1])) continue;
            store(k_presets[p].values[i].key, k_presets[p].values[i].v[v - 1]);
        }
    }
    settings_save();
}

/* The arrows of a preset spinner never go to Custom: the value stays in 1..n (Difficulty 1..5, Rules 1..2...), then the
   preset is applied (its options rewritten), at the bound too. DISPLAY is written by the game at the next frame its
   spinner is drawn (settings_display_preset_frame, Auto by its rule): nothing here. */
static void preset_step(const SettingDef *def, int p, int dir) {
    int n = label_count(def->labels) - 1, v = (int)settings_get(def) + dir, i;
    if (v < 1) v = 1;
    if (v > n) v = n;
    store(def->key, (float)v);
    for (i = 0; k_presets[p].rewrites && k_presets[p].values != k_display && v <= 5 && i < k_presets[p].count; i++) {
        if (isnan(k_presets[p].values[i].v[v - 1])) continue;
        store(k_presets[p].values[i].key, k_presets[p].values[i].v[v - 1]);
    }
    settings_save();
}

void settings_step(const SettingDef *def, int dir) {
    float v = settings_get(def);
    int p = preset_index(def->key);
    if (p >= 0 && def->type == SET_LIST) {
        preset_step(def, p, dir);
        return;
    }
    if (def->type == SET_LIST) {
        int n = label_count(def->labels);
        int i = ((int)v + dir + n) % n;
        settings_set(def, (float)i);
    } else if (def->type == SET_CHECK) {
        settings_set(def, v > 0.5f ? 0.0f : 1.0f);
    } else if (def->type == SET_TIME) {
        if (v < 0) {
            v += (float)dir;
            if (v > -1 + 0.5f) v = 0;
        } else {
            v += def->step * (float)dir;
            if (v < 0) v = -1;
        }
        settings_set(def, v);
    } else {
        settings_set(def, v + def->step * (float)dir);
    }
}

void settings_slider_range(const SettingDef *def, float *lo, float *hi) {
    if (def->slider_max > def->slider_min) {
        *lo = def->slider_min;
        *hi = def->slider_max;
    } else {
        *lo = def->min;
        *hi = def->max;
    }
}

void settings_slider_snap(const SettingDef *def, float value) {
    float before = settings_get(def);
    store(def->key, value);
    store(def->key, settings_get(def));
    if (settings_get(def) == before) return;
    if (strcmp(def->key, SETTINGS_FFB_STRENGTH) == 0) {
        settings_ffb_strength_apply();
        return;
    }
    if (season_index(def->key) >= 0) {
        Value *slot = value_slot(def->key, 0);
        if (slot) slot->own = 0;
        if (g_season_changed) g_season_changed();
        return;
    }
    settings_save();
}

/* A slider's text, its class's +0xB0 (spec_pages_osc 1.5), in the x87's single precision as the game's display runs it. */
static void slider_text(const SettingDef *def, float v, char *out, size_t cap) {
    float lo, hi;
    settings_slider_range(def, &lo, &hi);
    if (def->slider & SLIDER_INT) {
        /* sub_4C7780, sub_4DF340: "%d%%" of the integer. */
        snprintf(out, cap, "%d%%", (int)v);
    } else if (def->slider & SLIDER_NOTCH) {
        /* sub_4C73E0: the notch q of 41 over the range less 20, "%d%%" of 5 q. */
        snprintf(out, cap, "%d%%", 5 * ((int)((v - lo) * 40.0f / (hi - lo)) - 20));
    } else if (def->slider & SLIDER_SHARE) {
        /* sub_4C7360: the share of the range x 100, cut. */
        snprintf(out, cap, "%d%%", (int)((v - lo) * 100.0f / (hi - lo)));
    } else if (def->slider & SLIDER_CUT) {
        /* sub_4C8810, sub_4DF100: the value x 100, cut. */
        snprintf(out, cap, "%d%%", (int)(v * 100.0f));
    } else {
        /* sub_4BFDF0: the value x 100 + 0.5, cut. */
        snprintf(out, cap, "%d%%", (int)(v * 100.0f + 0.5f));
    }
}

float settings_fraction(const SettingDef *def) {
    float hi = limit_of(def);
    return hi > def->min ? (settings_get(def) - def->min) / (hi - def->min) : 0.0f;
}

void settings_set_fraction(const SettingDef *def, float t) {
    float hi = limit_of(def);
    float v;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    v = def->min + t * (hi - def->min);
    if (def->step > 0) {
        double k = floor((double)((v - def->min) / def->step) + 0.5), inv = 1.0 / (double)def->step, n = floor(inv + 0.5);
        if (def->step < 1 && fabs(inv - n) < 1e-3) {
            /* A step of 1/n (0.01, 0.002): the notch is the decimal (k + min n) / n, so that -1 + 170 x 0.01 is 0.7f and
               the middle of -1..1 is 0 (the strength slider's "%d%%" cuts towards zero: 0.69999993 would read 69 %,
               and a value a hair under 0 is negative). */
            v = (float)((k + floor((double)def->min * n + 0.5)) / n);
        } else {
            v = def->min + (float)k * def->step;
        }
    }
    settings_set(def, v);
}

void settings_text(const SettingDef *def, char *out, size_t cap) {
    float v = settings_get(def);
    out[0] = 0;
    if (def->fallback == k_mp_file && strcmp(def->key, "Forced Driving View") == 0 && (int)v == 2) {
        /* sub_4DD640: "Nose", ", " and "Cockpit", each through the dictionary. */
        snprintf(out, cap, "%s, %s", lang_tr("Nose"), lang_tr("Cockpit"));
        return;
    }
    if (def->type == SET_LIST) {
        const char *p = def->labels;
        int index = (int)v;
        while (index > 0 && p) {
            p = strchr(p, '|');
            if (p) p++;
            index--;
        }
        if (p) {
            size_t n = strcspn(p, "|");
            if (n >= cap) n = cap - 1;
            memcpy(out, p, n);
            out[n] = 0;
        }
    } else if (def->type == SET_TIME) {
        int minutes = (int)v;
        if (minutes == -2) {
            str_copy(out, cap, "Random Daytime");
        } else if (minutes < 0) {
            str_copy(out, cap, "Track Default");
        } else {
            /* "AM" / "PM" through the dictionary (sub_4DAFD0); the whole value again at the spinner's draw. */
            snprintf(out, cap, "%d:%02d %s", (minutes / 60) % 12 == 0 ? 12 : (minutes / 60) % 12, minutes % 60, lang_tr(minutes < 720 ? "AM" : "PM"));
        }
    } else if (def->type == SET_CHECK) {
        str_copy(out, cap, v > 0.5f ? "On" : "Off");
    } else if (strstr(def->key, "RaceTimeScale") && v < 0.5f) {
        str_copy(out, cap, v < 0 ? "Use Race %" : "Off");
    } else if (strstr(def->key, "RaceTimeScale") && v < 1.5f) {
        str_copy(out, cap, "Normal");
    } else if (strcmp(def->key, "Vertical FOV Angle") == 0 && (int)v == 34) {
        str_copy(out, cap, "Default");
    } else if (strcmp(def->key, "Auto Detail Framerate") == 0 && v < 0.5f) {
        str_copy(out, cap, "Off");
    } else if (strcmp(def->key, "Starting Pos") == 0 && v < 0.5f) {
        str_copy(out, cap, "Random");
    } else if (def->type == SET_SLIDER) {
        /* The slider's class's text (the strength slider's "%d%%" of the value x 100 cut towards zero: sub_4DF100). */
        slider_text(def, v, out, cap);
    } else if (def->format) {
        snprintf(out, cap, def->format, v);
    } else {
        snprintf(out, cap, "%.0f%%", v * 100.0f);
    }
}

const char *settings_string(const char *key, const char *fallback) {
    Text *t = text_slot(key, 0);
    return t ? t->value : fallback;
}

void settings_set_string(const char *key, const char *value) {
    Text *t = text_slot(key, 1);
    if (t) {
        str_copy(t->value, sizeof(t->value), value);
        t->own = 1;
        settings_save();
    }
}
