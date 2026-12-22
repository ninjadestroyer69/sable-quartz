/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "race.h"

#include "ai.h"
#include "apps.h"
#include "cockpit.h"
#include "common.h"
#include "controls.h"
#include "crew.h"
#include "display.h"
#include "fsutil.h"
#include "gamerand.h"
#include "garage.h"
#include "glview.h"
#include "hud.h"
#include "lang.h"
#include "lights.h"
#include "loadbar.h"
#include "net.h"
#include "netreplay.h"
#include "objects.h"
#include "occl.h"
#include "particles.h"
#include "physics.h"
#include "prof.h"
#include "profile.h"
#include "rainfx.h"
#include "replay.h"
#include "sky.h"
#include "results.h"
#include "season.h"
#include "ffb.h"
#include "rearview.h"
#include "rfm.h"
#include "settings.h"
#include "shadows.h"
#include "simthread.h"
#include "plat.h"
#include "port.h"
#include "sound.h"
#include "spotter.h"
#include "spin.h"
#include "splash.h"
#include "steering.h"
#include "stepin.h"
#include "studio.h"
#include "track.h"
#include "vfx.h"
#include "water.h"
#include "weather.h"
#include "weather_fx.h"
#include "camera.h"
#include "cinema.h"
#include "pylon.h"
#include "drone.h"

#include <math.h>
#include <stdlib.h>
#include <strings.h>

#include "simmath.h" /* last: the C library's transcendental functions are poisoned after it */

static void pylon_numbers_forget(void);

#define LOCAL_CAMS 36 /* the four fixed names and 32 onboard (spec_cameras 1.2) */
#define TRACK_CAMS 128
#define CAM_PATH 20
#define SESSIONS 8

static int g_active;
static int g_driving;
/* A session without the local player's car (the kiosk's QuickRace, the game's byte_73476D = 0; spec_petits_systemes 9):
   the player's car is loaded (the AI's vehicle 0) but is no car of the field: not in the order, the results, the
   pictures or the sounds, no garage, never driven; the cameras watch the field's cars. */
static int g_no_player;
/* The player's pit and garage spot for the weekend (ai_player_garage), -1 without. */
static int g_spawn_pit = -1;
static int g_spawn_spot = -1;
static int g_watch = -1;
static int g_monitor;
static float g_look_yaw, g_look_pitch;
/* Glances of the driving cameras (spec_reglages C.2): pitch (up +), heading (right +), roll (right +) and the
   look commands held. */
static float g_glance[3], g_look_cmd[6];
static float g_eye[3];
static int g_eye_valid;
static float g_swing_yaw;
static float g_pos[3];
static float g_rot[9];
static char g_status[640];
static char g_message[96];
static float g_message_time;

/* ---------- cameras: the vehicle's LocalCams and the track's TV cameras ---------- */

/* Views (spec_cameras.md): the vehicle's LocalCams (NOSECAM, COCKPIT, TVCOCKPIT, SWINGMAN, onboard list) and the
   track's camera set (TrackingCam and StaticCam of <track>.cam). */
enum { CAM_COCKPIT, CAM_NOSE, CAM_TV_COCKPIT, CAM_ONBOARD, CAM_SWINGMAN, CAM_TRACKSIDE };

typedef struct LocalCam {
    char name[24];
    float fov[2];
    float clip[2];
    float lod;     /* LODMultiplier */
    float pos[3];  /* PositionOffset: left, up, rear */
    float ori[3];  /* OrientationOffset: pitch, heading, bank (rad) */
    float rate[3]; /* OrientationRate, 1/s per axis; 0 freezes that angle (bank: kept level) */
    float radius;
    float radius_limits[2];
    float pitch_limits[2]; /* PitchLimits (degrees); have_pitch_limits 0: none in the file */
    int have_pitch_limits;
} LocalCam;

/* One vehicle's cameras: the .cam of its VEH (Cameras=) and the eye points of its cockpit info. */
typedef struct VehCams {
    char veh[PATH_CAP]; /* the .veh read, empty when none */
    LocalCam cam[LOCAL_CAMS];
    int count;
    float eyepoint[3], target[3], tv_offset[3];
    int has_target, has_eyepoint;
    /* g7 (spec_retros_cockpit 1.3, 1.4, 6): MirrorPos (Eyepoint + (0, -0.09, -0.95) without it), the mirror's plane made
       from them at the car's load, and CockpitVibrationMag (x 1e-4; 6e-7 without it). */
    float mirror_pos[3];
    int has_mirror;
    RvMirror mirror;
    float vib_mag;
} VehCams;

/* Track cameras. Position, ActivationLocation and ControlPoint are stored negated in the file (spec_cameras,
   conventions): the values here are world positions. */
typedef struct TrackCam {
    char name[24];
    int tracking;           /* TrackingCam; else StaticCam */
    float pos[3];
    float ori[3];           /* Orientation: pitch, heading, roll */
    float fov[2];           /* Fov=(horizontal, vertical); only the vertical is used */
    float clip[2];
    float lod;
    float act[3];
    float act_radius;
    float track_rate, move_rate;
    float offset[3];        /* PositionOffset, world axes, added to the aim point */
    int flags;              /* Flags1: 1 zoom with distance, 2 path paced by the car, 4 shake (static) */
    int groups;             /* Groups bit mask, 1 when absent */
    float path[CAM_PATH][3];
    int path_count;
    /* ListenerPos (lpos_set once read: the constructor's -FLT_MAX means none) and ListenerVol (1 without), read by both
       classes of trackside cameras (sub_43DC30, sub_440050) and given to the sound each frame (sub_43C7B0). */
    float lpos[3], lvol;
    int lpos_set;
    /* Live state */
    float now[3];           /* current position */
    float look[2];          /* current pitch, heading */
    float zoom;
    float shake_base[3];
    int shake_on;
} TrackCam;

static VehCams g_vc_player, g_vc_watch;
static const VehCams *g_vc = &g_vc_player; /* cameras of the car being followed */
static TrackCam g_tcam[TRACK_CAMS];        /* TrackingCams in file order, then StaticCams in file order */
static int g_tcam_count, g_tcam_tracking;
static int g_tcam_cur = -1;
static const TrackCam *g_view_tc;          /* the trackside camera of the view being prepared (its listener) */
static float g_tc_t;                       /* path parameter of the current TrackingCam */
static int g_tc_dir = 1, g_tc_path_init, g_tc_reset;
static int g_tmode = 9, g_tmask = 1;       /* trackside mode: 1, 2, 4, 8 = that group, 9 = CYCLE */
static int g_tcycle_laps = -1;
static int g_spectator, g_spec_presses, g_spec_pending;
/* The drone camera in place of the spectator cameras (port choice ~Drone Camera, drone.h): flown while g_drone is set
   with the spectator mode on the track's cameras (drone_on). The view shown last, for its start (prepare_view): eye,
   aim, up, lens and move, and when. */
static int g_drone;
static float g_dv_eye[3], g_dv_target[3], g_dv_up[3], g_dv_vel[3], g_dv_fov, g_drone_vel[3];
static uint64_t g_dv_us;
static int g_dv_ok;
/* The multiplayer's mode (race_net_mode: 0 off line, 1 the server, 2 a client), and the server's Must Be Stopped and
   Forced Driving View (spec_multijoueur 8.7: its information's bits, applied by every machine, the host's too,
   sub_527D50 -> sub_5259A0): race_net_rules. */
static int g_net_mode, g_net_must_stop, g_net_forced_view;
static int pl_ai(void);
static float g_swing_pitch;
static int g_camera;      /* current view */
/* A cinematic script holds the cameras (CAMERA_ACQUIRE_CONTROL, byte_74EF6C): the track camera's automatic choice stops
   (sub_43B2B0; spec_mods_seuls 3). */
static int g_cam_held;
static int g_vcam;        /* vehicle camera kept while the view is on the track's cameras */
static int g_drive_k = 1; /* Driving Cameras index: 0 nose, 1 cockpit, 2 TV cockpit */
static int g_onboard;
static float g_lc_ang[3]; /* smoothed world pitch, heading, bank of an attached camera */
static int g_lc_valid;
static int g_rear_look;
static float g_steer_input; /* the player's steering input, -1..1: what turns their steering wheel */
static int g_last_follow = -2;
static float g_fvel[3];   /* world velocity of the followed car */
/* g7 (spec_retros_cockpit 6): the cockpit's vibration, its phases moved once a frame by the game time of the camera
   tick (g_frame_time, the change of the drawn clock, summed by cameras_step), and this frame's offset (world axes, the
   cockpit's eye; car axes, the rear view's eye) and rotation vector (car axes), set while the steps do not run. */
static RvVibration g_vib;
static float g_frame_time, g_vib_world[3], g_vib_local[3], g_vib_rot[3];

#define g_eyepoint (g_vc->eyepoint)
#define g_cam_target (g_vc->target)
#define g_tv_offset (g_vc->tv_offset)

static int floats_of(const char *line, const char *key, float *out, int n) {
    const char *p = strstr(line, key);
    int got = 0;
    if (!p) return 0;
    p += strlen(key);
    while (*p == ' ' || *p == '=' || *p == '(') p++;
    while (got < n && *p) {
        char *end;
        float v = strtof(p, &end);
        if (end == p) break;
        out[got++] = v;
        p = end;
        while (*p == ' ' || *p == ',') p++;
    }
    return got;
}

static const char *line_of(const char *p, char *out, size_t cap) {
    size_t n = 0;
    while (*p && *p != '\n' && *p != '\r') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    while (*p == '\n' || *p == '\r') p++;
    out[n] = 0;
    {
        char *c = strstr(out, "//");
        if (c) *c = 0;
    }
    return p;
}

/* LocalCam blocks go to the vehicle set being read, TrackingCam / StaticCam blocks to the track list. */
static VehCams *g_parse_vc;

static int fixed_name(const char *name) {
    return strcasecmp(name, "COCKPIT") == 0 || strcasecmp(name, "TVCOCKPIT") == 0 || strcasecmp(name, "NOSECAM") == 0 ||
           strcasecmp(name, "SWINGMAN") == 0;
}

static void parse_cams(const char *text) {
    char line[256];
    const char *p = text;
    LocalCam *lc = 0;
    TrackCam *tc = 0;
    int depth = 0;
    while (*p) {
        const char *s;
        p = line_of(p, line, sizeof(line));
        s = str_trim(line);
        if (!*s) continue;
        if (strchr(s, '{')) {
            depth++;
            continue;
        }
        if (strchr(s, '}')) {
            if (--depth <= 0) {
                depth = 0;
                lc = 0;
                tc = 0;
            }
            continue;
        }
        if (depth == 0) {
            const char *eq = strchr(s, '=');
            char name[24];
            if (!eq) continue;
            str_copy(name, sizeof(name), str_trim((char *)eq + 1));
            lc = 0;
            tc = 0;
            if (strncasecmp(s, "LocalCam", 8) == 0 && g_parse_vc) {
                /* A fixed name read twice: the last block wins. Other names fill the onboard list. */
                int k;
                for (k = 0; k < g_parse_vc->count && fixed_name(name); k++) {
                    if (strcasecmp(g_parse_vc->cam[k].name, name) == 0) lc = &g_parse_vc->cam[k];
                }
                if (!lc && g_parse_vc->count < LOCAL_CAMS) lc = &g_parse_vc->cam[g_parse_vc->count++];
                if (lc) {
                    memset(lc, 0, sizeof(*lc));
                    str_copy(lc->name, sizeof(lc->name), name);
                    lc->fov[0] = lc->fov[1] = 62.5f;
                    lc->clip[0] = 0.3f;
                    lc->clip[1] = 700.0f;
                    lc->lod = 1.0f;
                }
            } else if ((strncasecmp(s, "TrackingCam", 11) == 0 || strncasecmp(s, "StaticCam", 9) == 0) && g_tcam_count < TRACK_CAMS) {
                tc = &g_tcam[g_tcam_count++];
                memset(tc, 0, sizeof(*tc));
                str_copy(tc->name, sizeof(tc->name), name);
                tc->tracking = strncasecmp(s, "TrackingCam", 11) == 0;
                tc->fov[0] = 60.0f;
                tc->fov[1] = 45.0f;
                tc->clip[0] = 0.5f;
                tc->clip[1] = 1500.0f;
                tc->lod = 1.0f;
                tc->groups = 1;
                tc->zoom = 1.0f;
                tc->lvol = 1.0f;
                /* Reader default 100 m for a TrackingCam, constructor default 25 m for a StaticCam. */
                tc->act_radius = tc->tracking ? 100.0f : 25.0f;
            }
            continue;
        }
        if (lc) {
            floats_of(s, "Fov", lc->fov, 2);
            floats_of(s, "ClipPlanes", lc->clip, 2);
            floats_of(s, "LODMultiplier", &lc->lod, 1);
            floats_of(s, "PositionOffset", lc->pos, 3);
            floats_of(s, "OrientationOffset", lc->ori, 3);
            floats_of(s, "OrientationRate", lc->rate, 3);
            floats_of(s, "RadiusLimits", lc->radius_limits, 2);
            if (strncasecmp(s, "PitchLimits", 11) == 0) lc->have_pitch_limits = floats_of(s, "PitchLimits", lc->pitch_limits, 2) > 0;
            if (strncasecmp(s, "Radius=", 7) == 0) floats_of(s, "Radius", &lc->radius, 1);
        } else if (tc) {
            float f = 0;
            if (strncasecmp(s, "Position=", 9) == 0) floats_of(s, "Position", tc->pos, 3);
            if (strncasecmp(s, "PositionOffset", 14) == 0) floats_of(s, "PositionOffset", tc->offset, 3);
            if (strncasecmp(s, "Orientation=", 12) == 0) floats_of(s, "Orientation", tc->ori, 3);
            floats_of(s, "Fov", tc->fov, 2);
            floats_of(s, "ClipPlanes", tc->clip, 2);
            floats_of(s, "LODMultiplier", &tc->lod, 1);
            floats_of(s, "ActivationLocation", tc->act, 3);
            floats_of(s, "ActivationRadius", &tc->act_radius, 1);
            floats_of(s, "TrackingRate", &tc->track_rate, 1);
            floats_of(s, "MovementRate", &tc->move_rate, 1);
            if (strncasecmp(s, "Flags1", 6) == 0 && floats_of(s, "Flags1", &f, 1)) tc->flags = (int)f;
            if (strncasecmp(s, "Groups", 6) == 0 && floats_of(s, "Groups", &f, 1)) tc->groups = (int)f;
            /* The game's keys are read without case. */
            if (strncasecmp(s, "ListenerPos", 11) == 0 && floats_of(s + 11, "", tc->lpos, 3) == 3) {
                /* Method 8 gives it only above -1.7014117e38 (the unset mark); a file's value always is. */
                tc->lpos_set = tc->lpos[0] > -1.7014117e38f;
            }
            if (strncasecmp(s, "ListenerVol", 11) == 0) floats_of(s + 11, "", &tc->lvol, 1);
            if (strncasecmp(s, "ControlPoint", 12) == 0 && tc->path_count < CAM_PATH &&
                floats_of(s, "ControlPoint", tc->path[tc->path_count], 3) == 3) {
                tc->path_count++;
            }
        }
    }
}

/* The fixed cameras the game creates when the file has none of that name (spec_cameras 1.2). */
static const LocalCam *vc_fixed(const VehCams *vc, const char *name) {
    static LocalCam fallback;
    int i;
    for (i = 0; vc && i < vc->count; i++) {
        if (strcasecmp(vc->cam[i].name, name) == 0) return &vc->cam[i];
    }
    memset(&fallback, 0, sizeof(fallback));
    str_copy(fallback.name, sizeof(fallback.name), name);
    fallback.fov[0] = 60.0f;
    fallback.fov[1] = 45.0f;
    fallback.clip[0] = 0.5f;
    fallback.clip[1] = 500.0f;
    fallback.lod = 1.0f;
    fallback.rate[0] = fallback.rate[1] = fallback.rate[2] = 360.0f;
    return &fallback;
}

static const LocalCam *local_cam(const char *name) {
    return vc_fixed(g_vc, name);
}

/* Every LocalCam other than the four fixed names is an onboard camera, in file order, 32 at most. */
static int onboard_count(void) {
    int i, n = 0;
    for (i = 0; i < g_vc->count; i++) n += !fixed_name(g_vc->cam[i].name);
    return n > 32 ? 32 : n;
}

static const LocalCam *onboard_cam(int index) {
    int i, n = 0;
    for (i = 0; i < g_vc->count; i++) {
        if (!fixed_name(g_vc->cam[i].name) && n++ == index) return &g_vc->cam[i];
    }
    return 0;
}

/* Some .cam files carry NUL bytes in their header line (Barcelona_GP): they are read as blanks. */
static void read_file_into(const char *path, void (*parse)(const char *)) {
    uint8_t *text = 0;
    size_t size = 0, i;
    if (read_file(path, &text, &size)) {
        uint8_t *z = realloc(text, size + 1);
        if (z) {
            text = z;
            for (i = 0; i < size; i++) {
                if (!text[i]) text[i] = ' ';
            }
            text[size] = 0;
            parse((const char *)text);
        }
        free(text);
    }
}

static void parse_cockpit(const char *text) {
    char line[256];
    const char *p = text;
    VehCams *vc = g_parse_vc;
    while (*p && vc) {
        const char *s;
        p = line_of(p, line, sizeof(line));
        s = str_trim(line);
        if (strncasecmp(s, "Eyepoint", 8) == 0) vc->has_eyepoint |= floats_of(s, "Eyepoint", vc->eyepoint, 3);
        else if (strncasecmp(s, "CameraTarget", 12) == 0) vc->has_target |= floats_of(s, "CameraTarget", vc->target, 3);
        else if (strncasecmp(s, "TVOffset", 8) == 0) floats_of(s, "TVOffset", vc->tv_offset, 3);
        else if (strncasecmp(s, "MirrorPos", 9) == 0) vc->has_mirror |= floats_of(s, "MirrorPos", vc->mirror_pos, 3);
        else if (strncasecmp(s, "CockpitVibrationMag", 19) == 0 && floats_of(s, "CockpitVibrationMag", &vc->vib_mag, 1))
            vc->vib_mag *= 0.0001f;
    }
}

static char g_veh_value[96];

static void veh_value(const char *veh_path, const char *key) {
    uint8_t *text = 0;
    size_t size = 0;
    g_veh_value[0] = 0;
    if (read_file(veh_path, &text, &size)) {
        char line[256];
        const char *p = (const char *)text;
        while (*p) {
            char *s, *eq;
            p = line_of(p, line, sizeof(line));
            s = str_trim(line);
            eq = strchr(s, '=');
            if (!eq) continue;
            *eq = 0;
            if (strcasecmp(str_trim(s), key) == 0) {
                char *v = str_trim(eq + 1);
                if (*v == '"') {
                    char *q;
                    v++;
                    q = strchr(v, '"');
                    if (q) *q = 0;
                }
                str_copy(g_veh_value, sizeof(g_veh_value), v);
                break;
            }
        }
        free(text);
    }
}

/* VEH Cameras= (default.cam in the vehicle tree when absent) and Cockpit=. CameraTarget defaults to Eyepoint. The cockpit
   info is the game's merged text (sub_5662B0, phys_cockpit_text: the file, the VEH itself when it names none that is
   found, then the CPIT= lines of the vehicle's upgrade levels; ai: an AI car's). */
static void load_vehicle_cams(VehCams *vc, const char *veh_path, int ai) {
    char dir[PATH_CAP], path[PATH_CAP];
    char *text;
    memset(vc, 0, sizeof(*vc));
    if (!veh_path || !veh_path[0]) return;
    str_copy(vc->veh, sizeof(vc->veh), veh_path);
    vc->vib_mag = 0.00000060000002f; /* the reader's default (sub_563D10) */
    g_parse_vc = vc;
    parent_of(veh_path, dir, sizeof(dir));
    veh_value(veh_path, "Cameras");
    if (!g_veh_value[0]) str_copy(g_veh_value, sizeof(g_veh_value), "default.cam");
    if (walk_find(dir, g_veh_value, path, sizeof(path))) read_file_into(path, parse_cams);
    veh_value(veh_path, "Cockpit");
    if (!(g_veh_value[0] && walk_find(dir, g_veh_value, path, sizeof(path)))) path[0] = 0;
    if ((text = phys_cockpit_text(veh_path, ai, path, 0)) != 0) {
        parse_cockpit(text);
        free(text);
    }
    if (!vc->has_target) memcpy(vc->target, vc->eyepoint, sizeof(vc->target));
    if (!vc->has_mirror) {
        vc->mirror_pos[0] = vc->eyepoint[0];
        vc->mirror_pos[1] = vc->eyepoint[1] - 0.090000004f;
        vc->mirror_pos[2] = vc->eyepoint[2] - 0.94999999f;
    }
    /* The mirror at the car's load, from the default eye (no seat, no head) and the Rearview keys of that moment. */
    rv_mirror_shape(vc->eyepoint, vc->mirror_pos, settings_value("Rearview Width", 64.0f), settings_value("Rearview Height", 14.0f), &vc->mirror);
    g_parse_vc = 0;
}

/* Port tool ("carsurvey", apps.c apps_car_survey): a vehicle's cameras as its load reads them (load_vehicle_cams): its
   Cameras= value and the file found, its cockpit file, the cameras parsed, the eye point, the mirror's keys. */
size_t race_survey_cams(const char *veh_path, char *out, size_t cap) {
    char dir[PATH_CAP], path[PATH_CAP], cams[96], cockpit[96], cpath[PATH_CAP];
    VehCams *vc = calloc(1, sizeof(VehCams));
    size_t n;
    if (!cap) return 0;
    out[0] = 0;
    if (!vc) return 0;
    parent_of(veh_path, dir, sizeof(dir));
    veh_value(veh_path, "Cameras");
    str_copy(cams, sizeof(cams), g_veh_value);
    if (!g_veh_value[0]) str_copy(g_veh_value, sizeof(g_veh_value), "default.cam");
    if (!walk_find(dir, g_veh_value, path, sizeof(path))) path[0] = 0;
    veh_value(veh_path, "Cockpit");
    str_copy(cockpit, sizeof(cockpit), g_veh_value);
    if (!(g_veh_value[0] && walk_find(dir, g_veh_value, cpath, sizeof(cpath)))) cpath[0] = 0;
    load_vehicle_cams(vc, veh_path, 0);
    n = (size_t)snprintf(out, cap, "Cameras=%s -> %s; Cockpit=%s -> %s; %d cameras, eye point %.3f %.3f %.3f%s, MirrorPos %s",
                         cams[0] ? cams : "(none: default.cam)", path[0] ? path : "NOT FOUND", cockpit[0] ? cockpit : "(none)",
                         cockpit[0] ? (cpath[0] ? cpath : "NOT FOUND") : "-", vc->count, (double)vc->eyepoint[0], (double)vc->eyepoint[1],
                         (double)vc->eyepoint[2], vc->has_target ? ", a CameraTarget" : "", vc->has_mirror ? "given" : "from the eye point");
    free(vc);
    return n < cap ? n : cap - 1;
}

int race_vehicle_eye(const char *veh_path, int ai, float out[3]) {
    VehCams *vc = calloc(1, sizeof(VehCams));
    const LocalCam *ck = 0;
    int i, k, given;
    if (!vc) return 0;
    load_vehicle_cams(vc, veh_path, ai);
    for (i = 0; i < vc->count; i++)
        if (strcasecmp(vc->cam[i].name, "COCKPIT") == 0) ck = &vc->cam[i];
    given = vc->has_eyepoint || ck;
    if (given)
        for (k = 0; k < 3; k++) out[k] = vc->eyepoint[k] + (ck ? ck->pos[k] : 0.0f);
    free(vc);
    return given;
}

/* The track's .cam next to its GDB: TrackingCams first then StaticCams, each in file order. Position,
   ActivationLocation and ControlPoint are stored negated. A path needs 4 points. */
static void load_track_cams(const char *gdb_path) {
    char dir[PATH_CAP], path[PATH_CAP], name[96];
    const char *slash = strrchr(gdb_path, '/');
    char *dot;
    int i, k;
    g_tcam_count = g_tcam_tracking = 0;
    g_tcam_cur = -1;
    parent_of(gdb_path, dir, sizeof(dir));
    str_copy(name, sizeof(name), slash ? slash + 1 : gdb_path);
    dot = strrchr(name, '.');
    if (!dot || (size_t)(dot - name) + 5 >= sizeof(name)) return;
    strcpy(dot, ".cam");
    g_parse_vc = 0;
    if (find_ci(dir, name, path, sizeof(path))) read_file_into(path, parse_cams);
    if (g_tcam_count > 0) {
        TrackCam *sorted = malloc(sizeof(TrackCam) * (size_t)g_tcam_count);
        int n = 0;
        if (!sorted) {
            g_tcam_count = 0;
            return;
        }
        for (k = 1; k >= 0; k--) {
            for (i = 0; i < g_tcam_count; i++) {
                if (g_tcam[i].tracking == k) sorted[n++] = g_tcam[i];
            }
            if (k == 1) g_tcam_tracking = n;
        }
        memcpy(g_tcam, sorted, sizeof(TrackCam) * (size_t)n);
        free(sorted);
    }
    for (i = 0; i < g_tcam_count; i++) {
        TrackCam *c = &g_tcam[i];
        for (k = 0; k < 3; k++) {
            int j;
            c->pos[k] = -c->pos[k];
            c->act[k] = -c->act[k];
            for (j = 0; j < c->path_count; j++) c->path[j][k] = -c->path[j][k];
        }
        if (c->path_count < 4) c->path_count = 0;
        memcpy(c->now, c->pos, sizeof(c->now));
        c->look[0] = c->ori[0];
        c->look[1] = c->ori[1];
    }
}

static void load_cameras(const char *gdb_path, const char *veh_path) {
    load_vehicle_cams(&g_vc_player, veh_path, 0);
    g_vc_watch.veh[0] = 0;
    g_vc = &g_vc_player;
    load_track_cams(gdb_path);
}

/* Fov=(a, b): b is the vertical angle; the horizontal follows the view's aspect in pixels (Hor+, glview_begin_scene).
   Player file "Vertical FOV Angle", read bounded to 34..100 as the game reads it: 34 keeps the cam file's, anything else
   applies to every camera on the car (display.h; spec_pc_video 1.4, 3.1). */
static float attached_vfov(const float fov[2]) {
    return display_attached_vfov(fov[1]);
}

static const int k_drive_cams[3] = {CAM_NOSE, CAM_COCKPIT, CAM_TV_COCKPIT};

/* "Starting View" 0 TV cockpit, 1 cockpit, 2 nosecam, 3 swingman, 4 track cameras in group 1 (the vehicle camera
   kept is then the swingman). Applied when the session loads and every time the player gets in (spec_cameras 1.3). */
static void apply_starting_view(void) {
    int v = (int)settings_value("Starting View", 1);
    /* Forced Driving View in multiplayer, the player driving his own car (sub_43B6A0): 1 keeps TV cockpit, cockpit or
       nosecam (else cockpit), 2 cockpit or nosecam (else cockpit), 3 the cockpit, 4 the track's cameras. */
    if (g_net_mode && g_net_forced_view > 0 && g_driving && !pl_ai()) {
        if (g_net_forced_view == 1 && v != 0 && v != 1 && v != 2) v = 1;
        else if (g_net_forced_view == 2 && v != 1 && v != 2) v = 1;
        else if (g_net_forced_view == 3) v = 1;
        else if (g_net_forced_view == 4) v = 4;
    }
    g_spectator = g_spec_pending = g_spec_presses = 0;
    g_drone = 0;
    g_lc_valid = 0;
    g_tcam_cur = -1;
    switch (v) {
    case 0: g_drive_k = 2; g_vcam = CAM_TV_COCKPIT; break;
    case 2: g_drive_k = 0; g_vcam = CAM_NOSE; break;
    case 3: g_drive_k = 1; g_vcam = CAM_SWINGMAN; break;
    case 4: g_drive_k = 1; g_vcam = CAM_SWINGMAN; break;
    default: g_drive_k = 1; g_vcam = CAM_COCKPIT; break;
    }
    g_camera = v == 4 && g_tcam_count > 0 ? CAM_TRACKSIDE : g_vcam;
    g_tmode = 1;
    g_tmask = 1;
}

static float wrap_angle(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

/* OrientationRate: an exponential approach per second, integrated in 1/512 s substeps. */
static float smooth_angle(float cur, float target, float rate, float dt) {
    int n = (int)(fabsf(dt) * 512.0f) + 1, i;
    float h = fabsf(dt) / (float)n, f = 0;
    for (i = 0; i < n; i++) f = sim_fminf(1.0f, f + rate * h * (1.0f - f));
    return cur + f * wrap_angle(target - cur);
}

/* ---------- sessions ---------- */

enum { SES_TEST, SES_P1, SES_P2, SES_P3, SES_P4, SES_QUALIFY, SES_WARMUP, SES_RACE };
static const char *const k_session_names[] = {"Test Day", "Practice 1", "Practice 2", "Practice 3", "Practice 4", "Qualifying", "Warmup", "Race"};

typedef struct Session {
    int kind;
    float seconds; /* 0 = open */
    int laps;
} Session;

static Session g_sessions[SESSIONS];
static int g_session_count, g_session;
static float failure_scale(void);
static void weather_push(void);
static void water_session(void);
/* The session clock, seconds into the session (dbl_9D5C80): a double, the sum of each step's game time at 53 bits, as the
   game's end of frame adds the frame's (sub_48F620, one of the functions that put the x87 at 53 bits:
   spec_multicorps 23, 26). The frame's code runs at Direct3D's 24 bits: an operation on the clock there is rounded to
   a float at once (CLK24), before it is compared or worked on further; a comparison of the clock itself is exact. Until
   27 November 2026 a float, which lost the clock's seconds over a session (2.4 s ahead at 30 min of steps of 1/60 s,
   2.8 s behind at an hour). The groups of the world pass (simeval.h) work on it at 53 bits. */
static double g_clock;
#define CLK24(x) ((float)(x))
static int g_over;
static int g_checkered; /* the player took the checkered flag in this race */
static RaceWeekend g_weekend;

/* Other cars share this GEN. ai_start opens one garage each and puts them on the grid or in that garage. The car
   models and pits are then known: the pit boxes take their cars' maps. */
static int stall_pit(void);
static void pitboxes_update(void);
static void push_race_control(void);
static void results_field(void);
static void session_close(void);
static void restart_race(void);
static void results_open(void);
static int g_sim_done;            /* the end of the session was simulated (Finish Session): every car is done */
static int g_left_garage;         /* the player's car went out on the track since it was last put in the garage */
static float g_time_scale = 1.0f; /* the session's time scale (the weather's) */
/* Pause and Time Acceleration (spec_commandes 11.2, 11.3; read by the main loop, main.c): the session paused by the
   command, and the game's time scale (1 or 30; the "*" after the monitor's session time), kept from one session to the
   next (M). Toggle use of hardware plugins (spec_commandes 15): its switch, on at the start (M). */
static int g_paused;
static float g_time_acc = 1.0f;
static int g_hw_plugins = 1;
/* ArcadeSupport (PLR, 0 by default, 0 to 255; spec_petits_systemes 1), read at each session's start: not 0, no false
   start (the player's brake and clutch held, phys arcade_hold) and no formation upkeep at a rolling start; 1, the
   hardware plugins switched off at the player's finish. */
static int g_arcade;
static int g_exit_menu, g_exit_sel; /* the menu of Escape in the car (spec_menus_seance_options 2.9) */
static int g_exit_was_paused;       /* byte_AB8AC4: the session was paused already when that menu opened */
static void (*g_next_hook)(int from_kind, int to_kind); /* Next Session's hook (apps.c: the championship) */
/* The career's hooks (apps.c, spec_carriere 2, 3): a session begins (Steward::Restart), a session closes, the race is
   restarted. Then what the steps count for it: the player car's time above 1 m/s under the player's control and under
   another (+23576 / +23572, reset at each session), its timed laps and its disqualifications not yet taken. */
static void (*g_start_hook)(int kind, int grid);
static void (*g_close_hook)(int kind, int laps, float best);
static void (*g_restart_hook)(void);
static float g_drive_own, g_drive_other;
static int g_timed_laps;
/* The player's timed laps not yet paid, grouped by the AIW's reference lap time at each line crossing (flt_74B658, the
   time the career's lap gain takes, sub_46A5C0): it only changes when the player takes the track again. */
static float g_timed_T[32];
static int g_timed_k[32], g_timed_n;
static float g_weekend_m;
static char g_restart_note[64];   /* test log: what last started the race again */
static int g_grid_slot0;          /* the player's grid slot of the weekend's setup, before any qualifying */
static char g_veh_path[PATH_CAP];      /* the player's VEH */
static int g_temp_body = -1;           /* Delay Vehicle Graphics: the temporary vehicle's body this track (-1 not tried yet) */
static void delayed_graphics_load(const char *when);
static void learn_read_note(void);
static void start_field(int on_grid) {
    /* The AI reads the session's kind for its pit (the qualifying order in a race). */
    push_race_control();
    ai_start(g_weekend.grid_slot, on_grid);
    pitboxes_update();
    results_field();
    learn_read_note();
}

/* Timing from the SCN trigger volumes. */
static int g_lap;
static float g_lap_start = -1.0f;
static int g_s1_seen; /* race: 1 once past the sector 1 line since the green, 2 once past the finish line */
static AiScore g_pl_score; /* where the player stands for the order (spec_classement), held once retired */
static float g_last_lap, g_best_lap;
static float g_sector[2];
/* HUD timing (spec_hud 7.1): the sector the car is in, the last crossing of each timing point ([0] the line, [1] and
   [2] the sector lines, cumulative from the line), the same points on the best lap, the best lap it beat. */
static int g_cur_sector;
static float g_split_now[3], g_best_split[3], g_prev_best, g_line_clock = -1.0f;
/* HUD damage picture: the dent severity of the eight places round the body (RaceHud.dent, sub_58FB40) and the wings
   knocked off. */
static int g_zone_dent[8];
static int g_wing_gone[2];
static int g_in_pits;
static int g_race_started;
static char g_pit_group[64];
static int g_limiter;
static int g_limiter_hint = 1; /* byte_73476C: the hint of the limiter left on, once in the run (sub_577170) */
static int g_horn; /* the Horn command held (the car's horn flag, spec_commandes 7.2) */
/* The seat and mirror adjustments of the player file (spec_commandes 8): Seat Adjustment Aft / Up and Mirror Adjustment
   Horizontal / Vertical, metres, held to the game's bounds [-0.1, 0.1]. Read when getting in, moved by the commands
   (the steps), handed back to the player file by race_commands_frame (main thread): dirty bit 1 the seat, 2 the mirror;
   the file written once the adjustment has stopped for half a second. */
#define SEAT_BOUND 0.1f
static float g_seat[2], g_mir_adj[2];
static int g_seat_dirty, g_seat_unsaved, g_seat_quiet;
/* Toggle Mirror (spec_commandes 7.3): the Rearview value to write (-1 none) and the rear view's picture to clear once. */
static int g_rearview_set = -1, g_mirror_clear;
/* The cameras' manager (spec_commandes 10; sub_43B8E0, sub_4390B0): the car watched from one's own (View Next / Previous
   / Original Vehicle; -1 one's own), Push To change camera view's own latch, the swingman's adjustments (spec_cameras 1.6,
   4.4: its orientation offset pitch and heading, its radius; kept from car to car, set 0 until first moved), the free
   view (on, its pitch / heading / bank and their speeds, its offset in the camera's axes (right, up, forward), its zoom
   on the field of view) and the frame's Cam Move offset with the free view off (right, down, forward, metres). */
static int g_drive_watch = -1, g_cc_armed = 1;
static int g_swing_set;
static float g_swing_ori[2], g_swing_r;
static int g_free;
static float g_free_ang[3], g_free_spd[3], g_free_off[3], g_free_zoom = 1.0f, g_cam_move[3];
static int g_headlights;
/* The steward's night check (spec_phares 4): the 40 Hz accumulator, the warnings' time, the warning of the last pass,
   and the headlights it lights itself while the game drives the car. */
static float g_dark_acc, g_dark_t;
static int g_dark_was, g_auto_lights;
static int g_trig_step; /* the lines the player's car met this step (timing) */

static float g_view_eye[3], g_view_target[3], g_view_up[3];
static int g_view_valid;
static float g_mass = 1000.0f;
/* The gear the heard car's gear-change sounds compare with, and whose it is (0 the player's car, 1 + i the AI car i,
   -1 none yet). The game's gear-change sounds are events of each car's own gearbox (the player's sub_56C330, the AI's
   sub_5952D0, spec_son 4.3), never of a gear set by a reload or of another car heard before: when the car heard changes,
   or its car is reloaded (sound_gear_owner(-1, ...)), the comparison starts again from its gear without a sound. Until
   18 November 2026 the port compared with the gear of whatever it heard last: a downshift sounded at every return to the
   monitor (the gear put back to neutral) and at each change of the watched car. */
static int g_sound_gear, g_sound_gear_car = -1;

static void sound_gear_owner(int car, int gear) {
    if (car == g_sound_gear_car) return;
    g_sound_gear_car = car;
    g_sound_gear = gear;
}
/* What the tyre sounds read of the player's car (spec_son 3.1): the game copies its wheels' g, Fmax, sliding speed and
   ground block into the vehicle at the car's 40 Hz tick (sub_593310 as a landmark), and the sounds of each frame read
   that copy. Taken here at the player's 40 Hz pass; the sounds never read the physics between two passes. */
static struct {
    float g[4], fmax[4], vc[4];
    int roll[4], skid[4];
    float pt[4][3]; /* the wheels' centres in the car's axes (the game's +0x2950: the physics wheel, its height live) */
    int pt_on;
} g_snd_tyre;
static int g_sound_start;
/* The loudest hit of the player's car since its last sound frame (sub_5A7BD0): its impulse in the first law's terms
   (hit_sound_j), what it met (SOUND_HIT_*) and its point in car space. */
static float g_hit_j;
static int g_hit_kind;
static float g_hit_pt[3];
static int g_green_said;

static void car_sound(float dt);
static void trackside_step(float dt);
static void swingman_step(float dt);
static float g_downshift_time;

/* The session's messages in log.txt ("msg:" lines, written with the relocations' journal, race_simlog_take): the
   steward's warnings, penalties and disqualifications can be read back from a test run. */
static char g_msg_notes[2048];
static int g_msg_notes_len;

/* Messages go to the HUD's message centre (level 3, white), as the game posts them. */
static void say(const char *text) {
    int n;
    str_copy(g_message, sizeof(g_message), text);
    g_message_time = 4.0f;
    hud_message(text, 3);
    replay_message(g_clock, 0, text, 3);
    n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "msg: %s (t %.2f s)\n", text, g_clock);
    if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
    else g_msg_notes[g_msg_notes_len] = 0;
}

/* ---------- The chat outside a network (spec_petits_systemes 2: sub_530350 -> sub_52F560, sub_4BD200) ----------
   A line "<the player's name>: <text>": the message centre at level 0, the replay, the results' stream (Chat), then the
   cars the AI drives (ai_chat: the learning's commands and the draws of a reply that goes nowhere). */
static const char *player_driver_now(void);
static int ini_int(const char *path, const char *key, int fallback);

/* The chat box's colour of a line (sub_4BD200): with Colorcode Chat (the profile's Multiplayer.ini, on by default) the
   colour of the vehicle whose current driver's name begins the line (the first in the order of the vehicles, the player's
   then the field's), from the game's table of 132 dark colours (sub_4BB3B0: red, green and blue in steps of 0x11 up to
   0x55, a^2 + g^2 + b^2 <= 30, black left out), the entry 17 (slot + 1) mod 132; opaque black when no driver begins it;
   without the option, the font's (0). ARGB. */
static unsigned chat_color(const char *line) {
    static unsigned table[132];
    static int made;
    char dir[PATH_CAP], path[PATH_CAP], file[PATH_CAP], name[64], team[8], cls[8];
    int on = 1, slot = -1, i;
    apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
    snprintf(dir, sizeof(dir), "%s/UserData", plat_own_root(apps_root()));
    if (find_ci(dir, name, path, sizeof(path)) && find_ci(path, "Multiplayer.ini", file, sizeof(file))) on = ini_int(file, "Colorcode Chat", 1);
    if (!on) return 0;
    if (!made) {
        int n = 0, r, g, b;
        for (r = 0; r < 6; r++)
            for (g = 0; g < 6; g++)
                for (b = 0; b < 6; b++)
                    if (r * r + g * g + b * b <= 30 && (r || g || b) && n < 132)
                        table[n++] = 0xFF000000u | ((unsigned)(0x11 * r) << 16) | ((unsigned)(0x11 * g) << 8) | (unsigned)(0x11 * b);
        made = 1;
    }
    if (!g_no_player && strncmp(line, player_driver_now(), strlen(player_driver_now())) == 0) slot = 0;
    for (i = 0; slot < 0 && i < ai_count(); i++) {
        const char *d = ai_bot_name(i);
        if (strncmp(line, d, strlen(d)) == 0) slot = ai_slot(i);
    }
    return slot < 0 ? 0xFF000000u : table[(17 * (slot + 1)) % 132];
}

static void chat_line(const char *text) {
    char name[64], team[8], cls[8], line[128];
    apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
    /* "<name>: " then the text (sub_4B4930: "%s: "), the name at most 63 characters and the line 127 (sub_52F560). */
    name[63] = 0;
    snprintf(line, sizeof(line), "%s: %s", name, text);
    /* The session's chat boxes (sub_4BD200): the line in its colour, the box's sound (sub_54AA40(4, 1)). */
    apps_chat_add(line, chat_color(line));
    sound_chat_in(1.0f);
    hud_message(line, 0);
    replay_message(g_clock, 0, line, 0);
    results_stream("Chat", g_clock, line);
    {
        int n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "msg: %s (t %.2f s)\n", line, g_clock);
        if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
        else g_msg_notes[g_msg_notes_len] = 0;
    }
    ai_chat(line);
}

/* (test log) The field's cars that read a learned <scene>.ini at their start (Autocalibrate AI Mode). */
static void learn_read_note(void) {
    char path[PATH_CAP];
    int k = ai_learn_read_take(path, sizeof(path)), n;
    if (k <= 0) return;
    n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "learn: %d car(s) read %s (t %.2f s)\n", k,
                 path, g_clock);
    if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
    else g_msg_notes[g_msg_notes_len] = 0;
}

/* A line typed in the chat's box (sub_4C3BB0): outside a network it is sent only while the AI learns. 1 when sent. */
int race_chat_typed(const char *text) {
    if (text && text[0] && net_active()) return net_chat_send(text);
    if (!g_active || !text || !text[0] || !ai_learning()) return 0;
    chat_line(text);
    return 1;
}

/* What Autocalibrate AI Mode says (ai.c's hook; sub_430FC0, sub_41C150, sub_4316E0). The centre's messages and the
   chat's first line go through the dictionary; the AI's four other lines ("I can do better...", "Track Learning
   successful...", "I am currently hoping for...", "next lap will be my last") are printed with the exe's English format
   and posted through the chat (sub_530350 -> sub_52F560), which looks nothing up: English in every language
   (sub_4316E0, sub_423430). Until 27 November 2026 the port looked them up. */
static void learn_event(int what, float value) {
    char text[160];
    switch (what) {
    case 1:
        chat_line(lang_tr("Track learning started.  Stay out of my way, human."));
        say(lang_tr("Learning mode Activated"));
        break;
    case 2:
        snprintf(text, sizeof(text), "I can do better. Off by %0.2f meters", (double)value);
        chat_line(text);
        break;
    case 3:
        say(lang_tr("Learning mode Deactivated"));
        break;
    case 8: {
        /* (test log) the learning car's lap: its error, the tolerance, the steps and their cost */
        unsigned steps;
        double us;
        float tol, err;
        int n;
        ai_learn_stats(&steps, &us, &tol, &err);
        n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len,
                     "learn: lap error %.2f m, tolerance %.2f m, %u steps, %.1f us each (t %.2f s)\n", (double)err, (double)tol, steps, us, g_clock);
        if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
        else g_msg_notes[g_msg_notes_len] = 0;
        break;
    }
    case 7: {
        /* (test log) the file just written */
        int n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "learn: wrote %s (t %.2f s)\n",
                         ai_learn_file(), g_clock);
        if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
        else g_msg_notes[g_msg_notes_len] = 0;
        break;
    }
    case 4:
        snprintf(text, sizeof(text), "Track Learning successful at %0.2f meters", (double)value);
        chat_line(text);
        break;
    case 5:
        /* The replies to the chat's "status" and "finish" (sub_423430). */
        snprintf(text, sizeof(text), "I am currently hoping for %0.2f meters", (double)value);
        chat_line(text);
        break;
    case 6:
        chat_line("next lap will be my last");
        break;
    default:
        break;
    }
}

/* ---------- Toggle AI Control (spec_controle_ia) ----------
   The command asks for a switch (sub_461870): to the AI at the next step, back to the player after the PLR's Driver
   Hotswap Delay with the countdown "AI Control: n second(s)" / "Player Control: n second(s)"; no new request while one
   waits. The AI drives the car with ai.c's controller and the AI physics (ai_player_take); the full model is frozen
   until the car is given back, posed in motion (ai_player_give). g_ai_due is the switch's clock (-1 none).
   The lap's control and aids word (spec 3.4): bit 0 the AI drove, bit 1 the player drove, then each aid's highest
   level (2 bits each: TC 2, ABS 4, Stability 6, AutoShift 8, Steering 10, Braking 12; Clutch 14, Invulnerable 15,
   Opposite 16, SpinRecovery 17, AutoPit 18, AutoLift 19, AutoBlip 20), set once a second and at each switch, kept with
   the lap at the line (results). */
static float g_ai_due = -1.0f;
static unsigned g_ctl_word;
static float g_ctl_next;
static int g_ai_stops;
static char g_ai_shown[48];
static char g_ai_notes[1024];
static int g_ai_notes_len;
static float g_ai_log_next;

static int g_pit_ai_stop; /* the brakes held for the rest of the AI's stop (counted by the AI): no second pit stop */
/* No AI Control 0 (spec_controle_ia 2.6; sub_4BCF20, sub_4BCE50): the player finished or disqualified, the black bars
   close in 0.5 s and the game goes back to the monitor 5 s later. The clock it began at (-1 none). */
static float g_mon_t0 = -1.0f;

static int pl_ai(void) {
    return ai_player_driven();
}

static float pl_throttle(void) {
    return pl_ai() ? ai_player_throttle() : phys_throttle_input();
}

static float pl_brake(void) {
    return pl_ai() ? ai_player_brake() : phys_brake_input();
}

static void ai_drop(void);
static void ai_note(const char *text);

/* Session lengths (sub_489470, spec_seances 3.1): <Session>Duration in minutes and <Session>Laps by the rules' four
   levels (GDB, season, DefaultScoring, root); without the key 60, 60, 45, 45, 60 and 30 minutes, 12 laps in qualifying,
   no lap limit elsewhere. */
static float scoring(const char *key, float fallback);
static float g_test_minutes; /* test word "sesmins=N" (race_test_session_minutes): every session but the race N minutes */

void race_test_session_minutes(float minutes) {
    g_test_minutes = minutes > 0 ? minutes : 0;
}

/* A multiplayer client's weekend: the server's sessions (race_net_sessions), 0 none. */
static int g_ns_n, g_ns_kind[8], g_ns_laps[8];
static float g_ns_secs[8];

static void build_sessions(const RaceWeekend *w) {
    static const char *const gdb_names[6] = {"Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup"};
    static const float defaults[6] = {60.0f, 60.0f, 45.0f, 45.0f, 60.0f, 30.0f};
    int i;
    g_session_count = 0;
    if (g_ns_n > 0) {
        /* The server's weekend (spec_multijoueur 8.1, 9.3): its sessions, their lengths and lap limits as its race.c
           made them. */
        for (i = 0; i < g_ns_n; i++) {
            g_sessions[g_session_count].kind = g_ns_kind[i];
            g_sessions[g_session_count].seconds = g_ns_secs[i];
            g_sessions[g_session_count++].laps = g_ns_laps[i];
        }
        return;
    }
    if (w->test_day) {
        g_sessions[g_session_count].kind = SES_TEST;
        g_sessions[g_session_count].seconds = 0;
        g_sessions[g_session_count++].laps = 0;
        return;
    }
    for (i = 0; i < 6; i++) {
        char key[32];
        if (w->first_kind > 0) {
            /* A championship: Practice 1, Practice 2 to 4 as ticked (and the season's session), the qualifying and
               the warm-up always (Run Practice1 and Run Warmup not read); the weekend starts at the season's session
               (race_load), and Restart Weekend goes back to Practice 1 as the game's does (sub_4647E0(1)). */
            int kind = SES_P1 + i;
            if (kind != w->first_kind && kind >= SES_P2 && kind <= SES_P4 && !w->run[i]) continue;
        } else if (!w->run[i]) {
            continue;
        }
        g_sessions[g_session_count].kind = SES_P1 + i;
        snprintf(key, sizeof(key), "%sDuration", gdb_names[i]);
        g_sessions[g_session_count].seconds =
            (g_test_minutes > 0 ? g_test_minutes : w->mp_minutes[i] > 0 ? w->mp_minutes[i] : scoring(key, defaults[i])) * 60.0f;
        snprintf(key, sizeof(key), "%sLaps", gdb_names[i]);
        g_sessions[g_session_count++].laps = i == 4 && w->mp_qual_laps > 0 ? w->mp_qual_laps : (int)scoring(key, i == 4 ? 12.0f : 0.0f);
    }
    g_sessions[g_session_count].kind = SES_RACE;
    g_sessions[g_session_count].laps = w->race_laps;
    g_sessions[g_session_count++].seconds = w->race_minutes > 0 ? w->race_minutes * 60.0f : 0;
}

static const Session *session(void) {
    return &g_sessions[g_session < g_session_count ? g_session : 0];
}

int race_session_is_race(void) {
    return g_session_count > 0 && session()->kind == SES_RACE;
}

static void refresh_pose(void) {
    /* While the AI drives, the car between its 40 Hz passes, as every AI car is drawn. */
    if (ai_player_driven()) ai_player_pose(g_pos, g_rot);
    else phys_pose(g_pos, g_rot);
}

/* The player's car's place at a pose of the model (world): its vehicle's 40 Hz object's position (+0x2898), which the
   full model's step writes at every step (sub_593310): the body's CG + R o, the whole car's CG aimed at by the
   placement (spec_controle_ia 16; under the AI the object's own position, its CG). The game's readers of a car's place
   take it: the lap distances and the order (sub_595A30, sub_595920, sub_4840F0), the flags and the blue flag
   (sub_46B7D0), the steward's cut track, the incidents, Vehicle Removal (sub_5A0DA0). Until 21 November 2026 the port
   gave them the origin of the player's model. */
static void place_of(const float pos[3], const float rot[9], float x[3]) {
    float l[3];
    int k;
    if (ai_player_driven()) {
        ai_point(-1, x);
        return;
    }
    phys_place_offset(l);
    for (k = 0; k < 3; k++) x[k] = pos[k] + rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
}

static void player_place(float x[3]) {
    place_of(g_pos, g_rot, x);
}

/* The player's scoring at the car's place. */
static int player_score(AiScore *o) {
    float x[3];
    player_place(x);
    return ai_player_score(x, o);
}

/* CrashRecovery (PLR QUICK / MULTI CrashRecovery, default 3) for the player's car as for the AI (sub_5A6E50 as a landmark;
   spec_replacements 2), every 0.125 s while it runs. Bit 2: upside down (up axis under 0.5) and under 5 m/s for more
   than 4 s, it is stopped and set back on its wheels where it is (heading kept, turned about its placement point).
   Bit 1: the pose (origin and the game's angles) is recorded each metre while every wheel has a ground triangle under it,
   at least three wheels on the car, under 45 degrees of lean, over 1 m/s and no failed check; every wheel without a
   triangle two checks running (a car beyond the map's edge or under it), or two or more of them for more than 24
   checks (3 s), send it back to that pose, stopped, exactly there. A wheel off the ground keeps its triangle: a car
   lifted in a crash is not moved (before 15 November it was, after a quarter of a second). A placement (garage, grid)
   clears the state; the first check then records the pose. Each check is followed by Vehicle Removal
   (player_removal). Returns 1 when the check ran. */
static struct {
    float t, flip_t, safe_pos[3], safe_ang[3];
    int safe_ok, fail_n;
    float rm_t, rm_ref[3]; /* Vehicle Removal: time stationary, the point it is measured from */
} g_crash;

static void crash_reset(void) {
    memset(&g_crash, 0, sizeof(g_crash));
}

static int player_crash_recovery(float dt) {
    int bits = (int)settings_value("CrashRecovery", 3.0f), r, s;
    float uy, v;
    g_crash.t += dt;
    if (g_crash.t < 0.125f) return 0;
    g_crash.t -= 0.125f;
    if (g_crash.t > 0.125f) g_crash.t = 0;
    refresh_pose();
    uy = g_rot[4];
    v = phys_speed();
    if (bits & 2) {
        if (uy >= 0.5f || v >= 5.0f) {
            g_crash.flip_t = 0;
        } else {
            g_crash.flip_t += 0.125f;
            if (g_crash.flip_t > 4.0f) {
                float from[3];
                char why[64];
                memcpy(from, g_pos, sizeof(from));
                snprintf(why, sizeof(why), "up %.2f v %.1f", uy, v);
                g_crash.flip_t = 0;
                phys_recover_upright(spin_front_z(0));
                refresh_pose();
                g_eye_valid = 0;
                ai_reloc_note(-1, "crash-flip", from, g_pos, why);
            }
        }
    }
    if (bits & 1) {
        phys_wheel_surface(&r, &s);
        if (!g_crash.safe_ok || (s == 0 && r >= 3 && uy > 0.7071f && v > 1.0f && g_crash.fail_n == 0)) {
            float dx = g_pos[0] - g_crash.safe_pos[0], dy = g_pos[1] - g_crash.safe_pos[1], dz = g_pos[2] - g_crash.safe_pos[2];
            if (!g_crash.safe_ok || dx * dx + dy * dy + dz * dz > 1.0f) {
                memcpy(g_crash.safe_pos, g_pos, sizeof(g_crash.safe_pos));
                phys_pose_angles(g_crash.safe_ang);
                g_crash.safe_ok = 1;
            }
        } else if ((s == r && g_crash.fail_n > 0) || g_crash.fail_n > 24) {
            float from[3];
            char why[96];
            memcpy(from, g_pos, sizeof(from));
            snprintf(why, sizeof(why), "wheels %d without ground %d checks %d up %.2f v %.1f", r, s, g_crash.fail_n, uy, v);
            phys_recover(g_crash.safe_pos, g_crash.safe_ang);
            refresh_pose();
            g_eye_valid = 0;
            ai_reloc_note(-1, "crash-track", from, g_pos, why);
        }
        g_crash.fail_n = s <= 1 ? 0 : (g_crash.fail_n < 255 ? g_crash.fail_n + 1 : 255);
    }
    return 1;
}

static void player_removal(void);

/* ---------- replay (spec_replay.md): the recorder's cars, and the cars at the replay time ---------- */

/* Slots of the recording: 0 the player, 1 + i AI car i. A file played back maps its slots onto the cars loaded for it
   (race_replay_map). Every AI car of the game's field (spec_nombre_adversaires 1). */
#define RP_CARS GAME_OPPONENTS_MAX
static int g_rp_player_slot;
static int g_rp_ai_slot[RP_CARS];
static int g_rp_mapped;          /* the mapping of a file is set */
/* Effects in a replay (spec_effets 15.2): the 40 Hz clock of the replayed passes, each car's compact state. */
static double g_fx_rp_t = -1.0e30;
static unsigned char g_fx_rp_state[RP_CARS + 1][VFX_STATE], g_fx_rp_on[RP_CARS + 1];
/* The remote cars' effects (protocol 15, race_fx_remote): each one's last compact state from its machine, its 40 Hz
   passes' clock. */
static double g_fx_net_t = -1.0e30;
static unsigned char g_fx_net_state[VFX_CARS][VFX_STATE], g_fx_net_on[VFX_CARS];
static int g_rp_said;            /* "Instant Replay: <key>" said in this session */
static int g_rp_instant;         /* an instant replay is running in this session */
static int g_rp_saved_cam[6];
/* In the car, the watched car and the free view as the instant replay found them (sub_44AB70 keeps the focused vehicle
   and the free view's switch, sub_44AD50 gives them back at its end when the player is in the car). */
static int g_rp_saved_watch = -1, g_rp_saved_free;
/* The drone camera flying as the instant replay began (port choice ~Drone Camera): back with the camera at its end. */
static int g_rp_saved_drone;
static int g_rp_replay_mode;     /* a .Vcr is being played: the session is only its stage */
static float g_rp_impact;        /* closing speed of a replayed impact on the followed car, for its sound */
static double g_rp_obj_t = -1.0e30; /* replay time the track's free objects have been run to */
static double g_rp_live;         /* session time an instant replay began at */
static int g_rp_monitor_req;     /* Auto Monitor Replay: an instant replay asked at the return to the monitor */

/* The track's free objects (spec_circuits 4), below. */
static float g_obj_acc;            /* session time the objects' 40 Hz pass has not run yet */
static float g_ai_mass[RP_CARS];   /* AI cars' masses for their contacts with the objects (0: not read yet) */
static void objects_step(float dt);
static void obj_tick_advance(float t_into_call);
static void obj_tick_pass(float t_into_call);
static void rp_objects_seek(double t);
static int piece_source(int car, int type, int index, ObjPartMesh *out);
static int piece_slot_car(int slot);

static int rp_on(void) {
    return g_active && replay_playing();
}

static int rp_slot(int ai) {
    if (ai < 0) return g_rp_mapped ? g_rp_player_slot : 0;
    if (ai >= RP_CARS) return -1;
    return g_rp_mapped ? g_rp_ai_slot[ai] : ai + 1;
}

static int rp_view(int ai, ReplayView *v) {
    return rp_on() && replay_view(rp_slot(ai), v);
}

/* The wheels drawn from a replayed state: front steer = steering x the lock seen while recording (0.35 rad when the
   file does not give it, a choice of the port), roll angle integrated from the recorded spin, the hub height. */
static void rp_wheels(const ReplayView *v, float steer[4], float roll[4], float offset[4][3]) {
    float lock = v->lock > 0 ? v->lock : 0.35f;
    int k;
    for (k = 0; k < 4; k++) {
        steer[k] = k < 2 ? v->steer * lock : 0;
        roll[k] = v->roll[k];
        offset[k][0] = offset[k][2] = 0;
        offset[k][1] = v->susp[k];
    }
}

/* What the views and the drawing read of AI car i: its replayed state while a replay plays, else the pose the game draws
   (its last tick carried to the frame's game clock, ai_pose_shown). */
static void car_ai_pose(int i, float pos[3], float rot[9]) {
    ReplayView v;
    if (rp_view(i, &v)) {
        memcpy(pos, v.pos, sizeof(v.pos));
        memcpy(rot, v.rot, sizeof(v.rot));
        return;
    }
    ai_pose_shown(i, pos, rot);
}

/* The frame's game clock past the end of the steps of the state the drawing reads (main.c: the time not yet stepped;
   race_set_display_lead). g_showlog: the test word "showlog" (race_test_showlog). */
static float g_shown_lead;
static int g_showlog;

void race_test_showlog(int on) {
    g_showlog = on;
}

/* Test word "camlog" (port; tools/camlog.py): a line a frame of the main view on where the watched car falls in it.
   g_cam_thumbs: the studio's clip pictures are being drawn (not the main view). */
static int g_camlog, g_cam_thumbs;

void race_test_camlog(int on) {
    g_camlog = on;
}

void race_set_display_lead(float lead) {
    g_shown_lead = lead;
    ai_set_display_lead(lead);
}

/* The player's car as the game draws it (sub_5A6500): its state carried to the frame's game clock by its body's velocity
   and spin; the AI's pose while the AI drives it; a replayed pose as it is. The views, the cameras and the effects read
   it; the steps keep g_pos. */
static void player_shown(float pos[3], float rot[9]) {
    ReplayView v;
    if (rp_view(-1, &v)) {
        memcpy(pos, g_pos, sizeof(g_pos));
        memcpy(rot, g_rot, sizeof(g_rot));
    } else if (ai_player_driven()) {
        ai_player_pose_shown(pos, rot);
    } else {
        float sv[3], sw[3];
        phys_shown_motion(sv, sw);
        ai_pose_carry(g_pos, g_rot, sv, sw, g_shown_lead, pos, rot);
    }
}

static int car_ai_rival(int i, float pos[3], float rot[9], float vel[3]) {
    ReplayView v;
    if (rp_view(i, &v)) {
        memcpy(pos, v.pos, sizeof(v.pos));
        memcpy(rot, v.rot, sizeof(v.rot));
        memcpy(vel, v.vel, sizeof(v.vel));
        return 1;
    }
    if (rp_on()) return 0;
    return ai_rival(i, pos, rot, vel);
}

static void car_ai_wheels(int i, float steer[4], float roll[4], float offset[4][3]) {
    ReplayView v;
    if (rp_view(i, &v)) rp_wheels(&v, steer, roll, offset);
    else ai_wheels(i, steer, roll, offset);
}

/* The spins the blurred images of AI car i read (spec_objets_etat 2.2): its own at its last tick, moved only within the
   game's 400 m gate (sub_5A6500, type 1); while a replay plays, the recorded ones, ungated (sub_480F30). */
static void car_ai_spin(int i, SpinWheels *w) {
    ReplayView v;
    ai_wheel_spin(i, w->spin, w->tread);
    w->spin_set = 1;
    w->spin_gate = 1;
    if (rp_view(i, &v)) {
        memcpy(w->spin, v.wheel, sizeof(w->spin));
        w->spin_gate = 0;
    }
}

static float car_ai_brake(int i) {
    ReplayView v;
    return rp_view(i, &v) ? v.brake : ai_brake(i);
}

static float car_ai_steer_input(int i) {
    ReplayView v;
    return rp_view(i, &v) ? v.steer : ai_steer_input(i);
}

static int car_ai_parked(int i) {
    return rp_on() ? 0 : ai_in_garage(i);
}

/* The safety car's slot in the replay (spec_replay 8.3: the game records it at 104 with its entry). */
#define RP_SC_SLOT (GAME_SLOTS - 1)
static float g_rp_sc_prev[3];
static double g_rp_sc_t = -1.0;
static int g_session_tod_min;     /* the session's time of day at its start (minutes), for the replay's header */
static uint8_t g_rp_order[GAME_SLOTS]; /* the standings last written to the replay */
static int g_rp_order_n = -1;

/* The recording's slot of a car (0 the player, 1 + i the AI car i), -1 none. A session without the local player's car (the
   kiosk, byte_73476D = 0) has no player's slot: the game puts its AI cars at the slots from 0 (sub_472580), and its
   recorder keeps the player's slot of the replay manager as the last session with a player left it (sub_450060 writes
   +0x1C18 only with a player; 0 at the first, the manager being zeroed): the cars are recorded at their slots from 0,
   no entry for the player, and the header names slot 0, which a reading turns into the first slot with an entry
   (sub_44C3B0). */
static int rp_rec_slot(int car) {
    if (car == 0) return g_no_player ? -1 : 0;
    return g_no_player ? car - 1 : car;
}

/* The recording's car of a slot (0 the player, 1 + i the AI car i), -1 none. */
static int rp_rec_car(int slot) {
    if (slot == RP_SC_SLOT) return slot;
    if (!g_no_player) return slot;
    return slot >= 0 && slot < RP_CARS ? slot + 1 : -1;
}

/* The recorder's source (spec_replay 3.1), from the accessors of the physics and the AI. */
static int rp_car(int slot, ReplayCar *c) {
    float steer[4], roll[4], off[4][3], p[3], r[9];
    int k;
    slot = rp_rec_car(slot);
    if (slot == RP_SC_SLOT) {
        /* The safety car while it is shown: its pose, its wheels' turn and steer; its velocity from its last pose. */
        float rl = 0, st = 0;
        int body = -1;
        char dir[8], liv[8];
        if (!ai_safety_car(c->pos, c->rot, &rl, &st, &body, dir, sizeof(dir), liv, sizeof(liv))) {
            g_rp_sc_t = -1.0;
            return 0;
        }
        if (g_rp_sc_t >= 0 && g_clock - g_rp_sc_t > 1e-4 && g_clock - g_rp_sc_t < 1.0) {
            for (k = 0; k < 3; k++) c->vel[k] = (c->pos[k] - g_rp_sc_prev[k]) / (float)(g_clock - g_rp_sc_t);
        }
        memcpy(g_rp_sc_prev, c->pos, sizeof(g_rp_sc_prev));
        g_rp_sc_t = g_clock;
        /* Its wheels' spin, the AI's own as the game records it (+0x2974 of each wheel; spec_objets_etat 2.2). */
        ai_wheel_spin(-1, c->wheel, 0);
        c->no_spin = 1;
        c->headlights = 1;
        c->parts = 0x3FFFFu & ~ai_sc_parts_gone();
        /* Its steering command is not kept by the AI (only the wheels' angle): 0. */
        c->steer = 0;
        return 1;
    }
    if (slot == 0) {
        PhysProbe pr;
        memcpy(c->pos, g_pos, sizeof(c->pos));
        memcpy(c->rot, g_rot, sizeof(c->rot));
        phys_body(p, r, c->vel);
        phys_probe(&pr);
        memcpy(c->spin, pr.local_rot, sizeof(c->spin));
        phys_wheels(steer, roll, off);
        for (k = 0; k < 4; k++) {
            c->susp[k] = off[k][1];
            c->wheel[k] = pr.wheel_rot[k];
        }
        c->engine = pr.rpm * 0.10471976f;
        c->gear = phys_gear_shown();
        c->throttle = pl_throttle();
        c->brake = pl_brake();
        c->steer = g_driving ? g_steer_input : 0;
        c->headlights = race_headlights_shown();
        c->in_pits = g_in_pits;
        /* Present parts (notes A): the wheels still on, the wings and DEBRIS pieces not knocked off (PHYS_GONE_* bits). */
        c->parts = 0x3FFFFu & ~phys_parts_gone();
        if (fabsf(g_steer_input) > 0.05f) c->lock = steer[0] / g_steer_input;
        return 1;
    }
    {
        int i = slot - 1;
        AiDash d;
        if (i < 0 || i >= ai_count() || i >= RP_CARS) return 0;
        ai_pose(i, c->pos, c->rot);
        if (!ai_rival(i, p, r, c->vel)) memset(c->vel, 0, sizeof(c->vel));
        memset(&d, 0, sizeof(d));
        ai_dash(i, &d);
        ai_wheels(i, steer, roll, off);
        /* Its wheels' spin: the AI model's own, as the game records it (+0x2974 of each wheel; spec_objets_etat 2.2). */
        ai_wheel_spin(i, c->wheel, 0);
        for (k = 0; k < 4; k++) c->susp[k] = off[k][1];
        c->no_spin = 1;
        c->engine = d.rpm * 0.10471976f;
        c->gear = d.gear;
        c->throttle = d.throttle;
        c->brake = d.brake;
        c->steer = ai_steer_input(i);
        {
            AiIncident inc;
            c->in_pits = ai_incident(i, &inc) && inc.where == 2;
        }
        c->parts = 0x3FFFFu & ~ai_parts_gone(i);
        if (fabsf(c->steer) > 0.05f) c->lock = ai_steer(i) / c->steer;
        return 1;
    }
}

static void rp_base(const char *path, char *out, size_t cap) {
    const char *b = path, *s;
    for (s = path; *s; s++) {
        if (*s == '/' || *s == '\\') b = s + 1;
    }
    str_copy(out, cap, b);
}

/* AI car ai's sounds (its vehicle 1 + ai), read with its own levels: a replayed car's entry's code (sub_480A90), else
   its AIUpgradeClass. */
static void other_sound_load(int ai, const char *veh_file) {
    unsigned char code[8];
    int has = ai_replay_upgrade_code(ai, code);
    phys_ai_code_begin(has ? code : 0);
    sound_other_load(1 + ai, veh_file);
    phys_ai_code_end();
}

/* The multiplayer's car states (net.c): car 0 the player's, 1 + i the AI car i, -1 the safety car, as the recorder
   samples them, with the AI's angular velocity in its car axes (its last tick's spin) and its gear. 0 when there is
   none. */
int race_net_car(int car, ReplayCar *c, int *gear) {
    memset(c, 0, sizeof(*c));
    if (car == -1 && g_active && !g_rp_replay_mode) {
        /* The safety car while it is shown (the multiplayer's slot 104): sampled as the recorder samples it (rp_car), its
           velocity from its last sample here (the recorder's own left alone). */
        static float prev[3];
        static double prev_t = -1.0;
        float rl = 0, st = 0;
        int body = -1, k;
        char dir[8], liv[8];
        if (!ai_safety_car(c->pos, c->rot, &rl, &st, &body, dir, sizeof(dir), liv, sizeof(liv))) {
            prev_t = -1.0;
            return 0;
        }
        if (prev_t >= 0 && g_clock - prev_t > 1e-4 && g_clock - prev_t < 1.0) {
            for (k = 0; k < 3; k++) c->vel[k] = (c->pos[k] - prev[k]) / (float)(g_clock - prev_t);
        }
        if (g_clock != prev_t) {
            memcpy(prev, c->pos, sizeof(prev));
            prev_t = g_clock;
        }
        ai_wheel_spin(-1, c->wheel, 0);
        c->no_spin = 1;
        c->headlights = 1;
        c->parts = 0x3FFFFu & ~ai_sc_parts_gone();
        if (gear) *gear = 0;
        return 1;
    }
    if (!g_active || g_rp_replay_mode || car < 0 || (car > 0 && car - 1 >= ai_count())) return 0;
    if (car > 0 && !ai_present(car - 1)) return 0;
    if (!rp_car(g_no_player ? car - 1 : car, c)) return 0;
    if (car > 0) {
        float rot[9], w[3], since;
        int k;
        if (ai_tick_state(car - 1, rot, w, &since)) {
            for (k = 0; k < 3; k++) c->spin[k] = rot[3 * k] * w[0] + rot[3 * k + 1] * w[1] + rot[3 * k + 2] * w[2];
        }
    }
    if (gear) *gear = c->gear;
    return 1;
}

/* A client's session clock moved to the server's (spec_multijoueur 11.1, net.c): between frames only. */
void race_clock_shift(double d) {
    if (g_active && !g_rp_replay_mode) g_clock += d;
}

/* A chat line or a system message of the multiplayer (net.c): the session's chat boxes, the car's message centre with
   Allow Chat In Car, the replay and the results' stream, as the game shows a chat (sub_4BD200). */
void race_chat_show(const char *line, int in_car) {
    if (!line || !line[0]) return;
    apps_chat_add(line, chat_color(line));
    sound_chat_in(1.0f);
    if (!g_active) return;
    if (in_car) hud_message(line, 0);
    replay_message(g_clock, 0, line, 0);
    results_stream("Chat", g_clock, line);
}

/* Who drives what (spec_replay 8.3): the driver, the VEH's file name, the livery's file name (the second name), the
   upgrade code of the vehicle's levels (sub_44A3D0 -> sub_47FB50: its list after the track's configuration,
   spec_physique_inventaire 3.5). */
static int rp_entry(int slot, ReplayEntry *e) {
    char team[32], cls[16], dir[PATH_CAP], liv[PATH_CAP];
    memset(e, 0, sizeof(*e));
    slot = rp_rec_car(slot);
    if (slot < 0) return 0;
    if (slot == RP_SC_SLOT) {
        /* The mod's safety car (its entry in the game's file: the driver of its VEH, the VEH, no livery name). */
        const Rfm *rfm = apps_rfm();
        float p[3], r[9], rl, st;
        int body;
        if (!rfm || !rfm->safety_car[0] || !ai_safety_car(p, r, &rl, &st, &body, dir, sizeof(dir), liv, sizeof(liv))) return 0;
        str_copy(e->driver, sizeof(e->driver), ai_bot_name(-2));
        rp_base(rfm->safety_car, e->veh, sizeof(e->veh));
        return 1;
    }
    if (slot == 0) {
        apps_driver(e->driver, sizeof(e->driver), team, sizeof(team), cls, sizeof(cls));
        rp_base(apps_vehicle_path(), e->veh, sizeof(e->veh));
        if (apps_player_livery(liv, sizeof(liv))) rp_base(liv, e->skin, sizeof(e->skin));
        phys_def_upgrade_code(0, e->upgrade);
        return 1;
    }
    if (slot - 1 >= ai_count()) return 0;
    {
        /* The car's own VEH (cheap: the opponent pool is not walked again). */
        AiDash d;
        ai_driver(slot - 1, e->driver, sizeof(e->driver), team, sizeof(team), cls, sizeof(cls));
        if (ai_dash(slot - 1, &d)) rp_base(d.veh_file, e->veh, sizeof(e->veh));
        ai_livery(slot - 1, dir, sizeof(dir), liv, sizeof(liv));
        rp_base(liv, e->skin, sizeof(e->skin));
        ai_upgrade_code(slot - 1, e->upgrade);
    }
    return 1;
}

/* The group of the record that marks a file carrying the records of the soft pieces (race.c soft_rec_piece), and whether
   the session's recording has it yet (soft_frame). */
#define SOFT_REC_MARK 255
static int g_soft_marked;

/* Session start (sub_4524D0): the recorder, unless a file is being played. */
static void rp_begin(void) {
    ReplayStart st;
    const Rfm *rfm = apps_rfm();
    char rfm_file[64] = "";
    if (g_rp_replay_mode) return;
    memset(&st, 0, sizeof(st));
    if (rfm) str_copy(rfm_file, sizeof(rfm_file), rfm->file);
    st.root = apps_root();
    st.gdb_path = apps_track_path();
    st.rfm_file = rfm_file;
    st.season = "";
    st.session = g_session_count ? session()->kind : 0;
    /* The player's slot of the header: ours, 0; without the local player's car, the one the last session with a player
       left (always 0 in the port: its player is the vehicle of slot 0). */
    st.player_slot = 0;
    st.slots = (g_no_player ? 0 : 1) + (ai_count() < RP_CARS ? ai_count() : RP_CARS);
    st.start_minutes = g_session_tod_min;
    st.sc_slot = RP_SC_SLOT;
    st.car = rp_car;
    st.entry = rp_entry;
    g_rp_said = 0;
    g_rp_sc_t = -1.0;
    g_rp_order_n = -1;
    replay_begin(&st);
    /* The records of the soft pieces' marker, at the session's first frame recorded (soft_frame). */
    g_soft_marked = 0;
}

/* The recording's slot of a car of the results (its vehicle slot, ai_slot): ours 0, AI car i 1 + i (rp_rec_slot). */
static int rp_slot_of_vehicle(int vslot) {
    int i, n = ai_count();
    if (vslot == 0) return rp_rec_slot(0);
    for (i = 0; i < n && i < RP_CARS; i++) {
        if (ai_slot(i) == vslot) return rp_rec_slot(1 + i);
    }
    return -1;
}

/* A timing line crossed (results.c, every car): the replay's timing event (class 3, 6; spec_replay 10.3). */
static void rp_cross(int vslot, int point, double et, float into, int lap) {
    int s = rp_slot_of_vehicle(vslot), car = s >= 0 ? rp_rec_car(s) : -1;
    float fuel = 0;
    /* The multiplayer: a car this machine drives tells the session its crossing (spec_multijoueur 12; net.c keeps the
       machine's own cars, queued for the next frame's datagrams). */
    if (net_active()) {
        float nf = 0;
        if (vslot == 0) {
            float cap = phys_fuel_capacity();
            nf = cap > 0 ? phys_fuel() / cap : 0;
        }
        net_cross(vslot, point, et, into, lap, nf);
    }
    if (s < 0 || car < 0 || !replay_recording() || g_rp_replay_mode) return;
    /* At a sector line, the time into the lap is the car's time since its lap began (the start the lap's time at the
       line is taken from: the green for the first lap of a race), not only since its last crossing of the line. */
    if (point != 0) {
        float start = -1.0f;
        if (car == 0) {
            start = g_lap_start;
        } else {
            AiDash d;
            if (ai_dash(car - 1, &d)) start = d.lap_start;
        }
        /* The crossing's double less the lap's float start, at 53 bits, the event's float (sub_46C6F0). */
        if (start >= 0 && et >= start) into = (float)(et - start);
    }
    /* The car's fuel over its tank at the crossing (sub_46C6F0: the 11th byte). */
    if (car == 0) {
        float cap = phys_fuel_capacity();
        fuel = cap > 0 ? phys_fuel() / cap : 0;
    } else {
        AiSim sim;
        if (ai_sim_get(car - 1, &sim)) fuel = sim.fuel;
    }
    replay_lap(g_clock, s, into, (float)et, lap, point, fuel);
}

/* The standings of the field while recording (class 3, 5; spec_replay 10.5): written when the order changes. */
static void rp_standings(void) {
    int cap = race_field_n(), n, r, k = 0, same;
    RaceStanding st[cap > 0 ? cap : 1];
    uint8_t order[GAME_SLOTS];
    if (!replay_recording() || g_rp_replay_mode || cap <= 0) return;
    n = race_standings(st, cap);
    for (r = 0; r < n && k < GAME_SLOTS; r++) {
        int s = st[r].ai < 0 ? rp_rec_slot(0) : st[r].ai < RP_CARS ? rp_rec_slot(1 + st[r].ai) : -1;
        if (s >= 0) order[k++] = (uint8_t)s;
    }
    same = k == g_rp_order_n && memcmp(order, g_rp_order, (size_t)k) == 0;
    if (same) return;
    memcpy(g_rp_order, order, (size_t)k);
    g_rp_order_n = k;
    replay_standings(g_clock, order, k);
}

/* The recorder's pass of a frame (sub_4527B0, each frame with the session's clock; spec_replay 3.1): the standings when
   they changed, the cars, then the free objects' events (sub_441F00). After the frame's steps: a frame without a step
   leaves the clock where it was, and the pass waits for more than 0.01 s. */
static void rp_pass(void) {
    if (!g_active || !replay_recording() || g_rp_replay_mode || g_rp_instant) return;
    rp_standings();
    replay_pass(g_clock);
    objects_replay_frame(g_clock);
}

/* ---- the game's other recorded events (spec_replay 10.1, 10.6) ---- */
static double g_rp_wx_t = -1.0e30;   /* session time of the weather's state last written (sub_5C3C80: weather +80) */
static unsigned char g_rp_wx[14];     /* that state (+84) */
static int g_rp_sky_said;             /* the clouds' maps written since the session's start (+76 lowered) */
static int g_rp_dent[RP_CARS + 1][8]; /* a replayed car's dents (its body's eight places: sub_58FB40, sub_58FDC0) */

static int rp_rec_live(void) {
    return g_active && replay_recording() && !g_rp_replay_mode && !g_rp_instant;
}

/* A gear change's or a hit's sound asked by sound.c (sub_5AFE80, sub_5AFFF0, sub_5A7BD0 record theirs). */
static void rp_vehicle_sound(int car, int id, int prio, float vol, float pitch) {
    int s;
    if (!rp_rec_live()) return;
    s = rp_rec_slot(car);
    if (s >= 0) replay_vehicle_sound(g_clock, s, id, prio, vol, pitch);
}

/* A storm's event as it happens (sub_5C3C80 sends it as a message: lightning class 1, 6; thunder class 2, 1). */
static void rp_storm(int kind, float value) {
    if (!rp_rec_live()) return;
    replay_storm(g_clock, kind == WEATHER_EV_THUNDER, value);
}

/* After the weather's update of the frame (sub_5C3C80): the clouds' maps once after the session's start (sub_5C1AF0, the
   state's time then put far back), then the state when it differs from the last written or 2.5 s after it. */
static void rp_weather_record(void) {
    unsigned char st[14];
    if (!rp_rec_live()) return;
    if (!g_rp_sky_said) {
        char s[32], r[32];
        /* The port's weather seed of the session first (its class 7: a replay draws the same Variable weather's
           chronology and the same sky again). */
        replay_weather_seed(g_clock, weather_seed(), weather_mode());
        track_cloud_maps(s, r, sizeof(s));
        replay_sky(g_clock, s, r);
        g_rp_sky_said = 1;
        g_rp_wx_t = -1.7e38;
    }
    weather_pack(st);
    if (fabs(g_clock - g_rp_wx_t) > 2.5 || memcmp(st, g_rp_wx, sizeof(st)) != 0) {
        replay_weather(g_clock, st);
        memcpy(g_rp_wx, st, sizeof(st));
        g_rp_wx_t = g_clock;
    }
}

/* The dent of the place hit (sub_58FB40): the eighth of the turn round the body of the point (car space, +x left, +z
   rear), at least 1 for a deformation of 0.35 m or less, else 2. */
static void dent_add(int dent[8], const float point[3], float depth) {
    int z = ((int)lrintf(sim_atan2f(point[2], point[0]) * 1.2732395f) + 10) % 8;
    if (z < 0) z += 8;
    if (depth * depth <= 0.1225f) dent[z] = dent[z] < 1 ? 1 : dent[z];
    else dent[z] = 2;
}

/* ---- The deformation of the cars' bodies (spec_deformation) ----
   The physics dents every car's hull at its damage and gives each operation (phys_take_dent); the steps' thread takes
   them at the end of each step (dents_take): the replay's message of a dent (sub_5A5250: class 1, sub-type 7, every car),
   the player's HUD places, and the drawing's queue (each car by its draw id: 0 the player, 1 + i the AI car i, -2 the
   safety car). The main thread hands the queue to the cars' bodies before its views and brings every body to the time
   drawn (dents_frame): a replay going back makes a body again from its list (sub_44AB70 -> sub_58C270). */
typedef struct DentPend {
    int car;
    DeformOp op;
} DentPend;
static DentPend *g_dent_pend;
static int g_dent_pend_n, g_dent_pend_cap;
static unsigned g_dent_seen; /* operations handed since the last line of the log */
static float g_dent_log_t;

static void dent_pend(int car, const DeformOp *op) {
    if (g_dent_pend_n >= g_dent_pend_cap) {
        int cap = g_dent_pend_cap ? 2 * g_dent_pend_cap : 64;
        DentPend *grown = realloc(g_dent_pend, (size_t)cap * sizeof(DentPend));
        if (!grown) return;
        g_dent_pend = grown;
        g_dent_pend_cap = cap;
    }
    g_dent_pend[g_dent_pend_n].car = car;
    g_dent_pend[g_dent_pend_n].op = *op;
    g_dent_pend_n++;
}

/* The drawing's model of a car by its draw id; -1 none. */
static int dent_body(int car) {
    if (car == 0) return 0;
    if (car == -2) return ai_sc_body();
    if (car >= 1 && car - 1 < ai_count()) return ai_body(car - 1);
    return -1;
}

/* ---- ~Hub Damage (port.h, the port's: PORTING "The deformation's suspension and hub (port choice)") ----
   Each car's hubs as its physics left them (phys_take_hub), kept by time: the drawing reads the state at the time drawn
   (the steps' clock, or a replay's time: going back shows the hubs as they were), the replay records each change as the
   port's event (replay_hub) and its playback puts it back (an entry already kept is not added again). One history per
   car by its draw id (0 the player, 1 + i the AI car i, -2 the safety car: index id + 2). */
typedef struct HubEntry {
    float t;
    float shift[4][3], turn[4][2], set[4];
    unsigned semi; /* ~Part Half Torn Off: the pieces hanging (PhysHub.semi) */
    unsigned cut;  /* ~Part Torn Off By The Air: the halves torn off (PhysHub.cut) */
} HubEntry;
typedef struct HubHist {
    HubEntry *e;
    int n, cap;
} HubHist;
typedef struct HubPend {
    int car;
    HubEntry e;
} HubPend;
static HubHist *g_hub_hist;
static int g_hub_hist_n;
static HubPend *g_hub_pend;
static int g_hub_pend_n, g_hub_pend_cap;

static void hub_hist_put(int car, const HubEntry *e) {
    HubHist *h;
    int at, k = car + 2;
    if (k < 0) return;
    if (k >= g_hub_hist_n) {
        int n = k + 1 > 2 * g_hub_hist_n ? k + 1 : 2 * g_hub_hist_n;
        HubHist *grown = realloc(g_hub_hist, (size_t)n * sizeof(HubHist));
        if (!grown) return;
        memset(grown + g_hub_hist_n, 0, (size_t)(n - g_hub_hist_n) * sizeof(HubHist));
        g_hub_hist = grown;
        g_hub_hist_n = n;
    }
    h = &g_hub_hist[k];
    for (at = 0; at < h->n; at++) {
        if (memcmp(&h->e[at], e, sizeof(*e)) == 0) return;
    }
    if (h->n >= h->cap) {
        int cap = h->cap ? 2 * h->cap : 8;
        HubEntry *grown = realloc(h->e, (size_t)cap * sizeof(HubEntry));
        if (!grown) return;
        h->e = grown;
        h->cap = cap;
    }
    at = h->n;
    while (at > 0 && h->e[at - 1].t > e->t) at--;
    memmove(h->e + at + 1, h->e + at, (size_t)(h->n - at) * sizeof(HubEntry));
    h->e[at] = *e;
    h->n++;
}

/* The car's hubs at the time t: its last entry not after t, 0 none (the game's: no hub moved). */
static const HubEntry *hub_hist_at(int car, float t) {
    const HubHist *h;
    int at;
    if (car + 2 < 0 || car + 2 >= g_hub_hist_n) return 0;
    h = &g_hub_hist[car + 2];
    for (at = h->n - 1; at >= 0; at--) {
        if (h->e[at].t <= t) return &h->e[at];
    }
    return 0;
}

static void hubs_clear(void) {
    int i;
    for (i = 0; i < g_hub_hist_n; i++) g_hub_hist[i].n = 0;
    g_hub_pend_n = 0;
    phys_hub_clear();
}

static void hub_entry_of(HubEntry *e, const float *f) {
    int w;
    memset(e, 0, sizeof(*e));
    e->t = f[24];
    for (w = 0; w < 4; w++) {
        memcpy(e->shift[w], f + 6 * w, 3 * sizeof(float));
        e->turn[w][0] = f[6 * w + 3];
        e->turn[w][1] = f[6 * w + 4];
        e->set[w] = f[6 * w + 5];
    }
    memcpy(&e->semi, f + 25, sizeof(e->semi));
    memcpy(&e->cut, f + 26, sizeof(e->cut));
}

/* The steps' changes (dents_take, the steps' thread): the replay's event, then the drawing's queue (dents_frame). */
static void hubs_take(void) {
    PhysHub ph;
    while (phys_take_hub(&ph)) {
        int car = ph.grid == AI_GRID_PLAYER ? 0 : ph.grid == AI_GRID_SC ? -2 : 1 + ph.grid - AI_GRID_FIELD, w;
        float f[REPLAY_HUB_FLOATS];
        for (w = 0; w < 4; w++) {
            memcpy(f + 6 * w, ph.shift[w], 3 * sizeof(float));
            f[6 * w + 3] = ph.turn[w][0];
            f[6 * w + 4] = ph.turn[w][1];
            f[6 * w + 5] = ph.set[w];
        }
        f[24] = ph.time;
        memcpy(f + 25, &ph.semi, sizeof(ph.semi));
        memcpy(f + 26, &ph.cut, sizeof(ph.cut));
        if (car >= 0 && rp_rec_live() && rp_rec_slot(car) >= 0) replay_hub(g_clock, rp_rec_slot(car), f);
        if (car >= 0) {
            /* To the other machines when the car is this one's (net.c, protocol 20). */
            NetDamage nd;
            memset(&nd, 0, sizeof(nd));
            nd.kind = 1;
            nd.time = ph.time;
            for (w = 0; w < 4; w++) {
                memcpy(nd.shift[w], ph.shift[w], sizeof(nd.shift[w]));
                nd.turn[w][0] = ph.turn[w][0];
                nd.turn[w][1] = ph.turn[w][1];
                nd.set[w] = ph.set[w];
            }
            nd.semi = ph.semi;
            nd.cut = ph.cut;
            net_damage_local(car, &nd);
        }
        if (g_hub_pend_n >= g_hub_pend_cap) {
            int cap = g_hub_pend_cap ? 2 * g_hub_pend_cap : 16;
            HubPend *grown = realloc(g_hub_pend, (size_t)cap * sizeof(HubPend));
            if (!grown) continue;
            g_hub_pend = grown;
            g_hub_pend_cap = cap;
        }
        g_hub_pend[g_hub_pend_n].car = car;
        hub_entry_of(&g_hub_pend[g_hub_pend_n].e, f);
        g_hub_pend_n++;
    }
}

/* The hubs' changes the physics has queued, into the history at once (the car reloaded at the monitor: its pieces back on
   it before the next frame draws it). Under sim_exclusive only. */
static void hubs_now(void) {
    int i;
    hubs_take();
    for (i = 0; i < g_hub_pend_n; i++) hub_hist_put(g_hub_pend[i].car, &g_hub_pend[i].e);
    g_hub_pend_n = 0;
}

/* The dedicated program draws nothing, so dents_frame never moves the steps' hubs into their history there: its loop does
   (race.h). Until 4 December 2026 its history stayed empty and both queues grew for the whole session. */
void race_dedicated_frame(void) {
    int i;
    if (!g_active) return;
    for (i = 0; i < g_hub_pend_n; i++) hub_hist_put(g_hub_pend[i].car, &g_hub_pend[i].e);
    g_hub_pend_n = 0;
    g_dent_pend_n = 0;
}

/* A remote car's damage from its own machine (net.c, protocol 20): its body's operations into the drawing's queue (with
   ~Deform AI Cars, as its own machine's: dents_take), its hubs into its history; the replay records them as its own. */
void race_damage_remote(int ai, const NetDamage *d) {
    int car = 1 + ai, s, k, w;
    if (ai < 0 || ai >= ai_count() || !d || !g_active || g_rp_replay_mode) return;
    s = rp_rec_live() ? rp_rec_slot(car) : -1;
    if (d->kind == 0) {
        for (k = 0; k < d->count && k < NET_DMG_OPS; k++) {
            DeformOp op;
            memset(&op, 0, sizeof(op));
            op.type = d->op[k].type;
            op.time = d->op[k].time;
            memcpy(op.p, d->op[k].p, sizeof(op.p));
            memcpy(op.v, d->op[k].v, sizeof(op.v));
            op.len = sqrtf(op.v[2] * op.v[2] + op.v[1] * op.v[1] + op.v[0] * op.v[0]);
            if (op.type == DEFORM_DENT && s >= 0) replay_deform(g_clock, s, op.p, op.v, op.time);
            if (port_on(PORT_DEFORM_AI_CARS)) dent_pend(car, &op);
        }
    } else {
        float f[REPLAY_HUB_FLOATS];
        HubEntry e;
        memset(f, 0, sizeof(f));
        for (w = 0; w < 4; w++) {
            memcpy(f + 6 * w, d->shift[w], 3 * sizeof(float));
            f[6 * w + 3] = d->turn[w][0];
            f[6 * w + 4] = d->turn[w][1];
            f[6 * w + 5] = d->set[w];
        }
        f[24] = d->time;
        memcpy(f + 25, &d->semi, sizeof(d->semi));
        memcpy(f + 26, &d->cut, sizeof(d->cut));
        if (s >= 0) replay_hub(g_clock, s, f);
        hub_entry_of(&e, f);
        hub_hist_put(car, &e);
    }
}

int race_net_hubs(int car, NetDamage *d) {
    const HubHist *h;
    const HubEntry *e;
    int w, any = 0;
    if (car + 2 < 0 || car + 2 >= g_hub_hist_n || !d) return 0;
    h = &g_hub_hist[car + 2];
    if (h->n <= 0) return 0;
    e = &h->e[h->n - 1];
    memset(d, 0, sizeof(*d));
    d->kind = 1;
    d->time = e->t;
    for (w = 0; w < 4; w++) {
        memcpy(d->shift[w], e->shift[w], sizeof(d->shift[w]));
        d->turn[w][0] = e->turn[w][0];
        d->turn[w][1] = e->turn[w][1];
        d->set[w] = e->set[w];
        any |= e->set[w] != 0;
    }
    d->semi = e->semi;
    d->cut = e->cut;
    return any || e->semi || e->cut;
}

/* A replay's event of a car's hubs: its floats, the time last. */
static void hub_replayed(int car, const void *data, int size) {
    float f[REPLAY_HUB_FLOATS];
    HubEntry e;
    if (car < 0 || size < 25 * (int)sizeof(float)) return;
    memset(f, 0, sizeof(f));
    memcpy(f, data, size < (int)sizeof(f) ? (size_t)size : sizeof(f));
    hub_entry_of(&e, f);
    hub_hist_put(car, &e);
}

/* The halves the air tore off car at or before the time t, 2 bits a piece (bit 0 its low half, bit 1 its high half): a half
   torn off still lies on the track as its object once a repair put the piece back (as the game's pieces knocked off, until
   Parts Duration, spec_circuits 10.6). */
static unsigned hub_hist_cut_by(int car, float t) {
    const HubHist *h;
    unsigned cut = 0;
    int at;
    if (car + 2 < 0 || car + 2 >= g_hub_hist_n) return 0;
    h = &g_hub_hist[car + 2];
    for (at = 0; at < h->n && h->e[at].t <= t; at++) cut |= h->e[at].cut;
    return cut;
}

/* ---- The soft pieces' records (PORTING "Soft pieces in the replays and at the monitor (port choice)") ----
   Each car's records of its soft pieces (spin.h spin_car_soft_capture), by its draw id (index id + 2) and within it by
   the record's key (its group and kind), in the order of their times: the live drawing's, kept for the session's instant
   replays (in the car and at the monitor) and written by the recorder (replay_soft); a file's, read at once when it
   opens (race_replay_map). A replay draws them (spin_car_soft_play): an instant replay always, a file when it carries
   them (a marker, group SOFT_REC_MARK, written at the start of each recorded session); a file without them (written
   before 25 November 2026) runs the panels again on its cars, as before. */
typedef struct SoftRecRef {
    float t;
    int off, size;
} SoftRecRef;
typedef struct SoftKey {
    int key, n, cap;
    SoftRecRef *e;
} SoftKey;
typedef struct SoftHist {
    SoftKey *k;
    int nk, capk;
    unsigned char *pool;
    size_t used, cap;
} SoftHist;
static SoftHist *g_soft_hist;
static int g_soft_hist_n;
static int g_soft_tl;         /* the file played carries the records */
/* A record's pieces read back from a file, by slot (replay_soft). */
typedef struct SoftAsm {
    int seq, count, size;
    unsigned have;
    unsigned char b[15 * REPLAY_SOFT_PIECE];
} SoftAsm;
static SoftAsm *g_soft_asm;
/* Two records in a row bracket the state's motion between them (a still spell ends with its last record written again,
   spin.c SNAP_GAP_STILL): the panels are carried from the first toward the second; further apart than this (a file
   whose records were cut), the first is held. */
#define SOFT_REC_SPAN 1.0f

static void soft_hist_clear(void) {
    int i, k;
    for (i = 0; i < g_soft_hist_n; i++) {
        for (k = 0; k < g_soft_hist[i].nk; k++) g_soft_hist[i].k[k].n = 0;
        g_soft_hist[i].used = 0;
    }
    g_soft_tl = 0;
    if (g_soft_asm) memset(g_soft_asm, 0, (size_t)256 * sizeof(SoftAsm));
}

/* The records kept (port tool, the log): their count and bytes. */
static void soft_hist_size(unsigned *recs, size_t *bytes) {
    int i, k;
    *recs = 0;
    *bytes = 0;
    for (i = 0; i < g_soft_hist_n; i++) {
        for (k = 0; k < g_soft_hist[i].nk; k++) {
            *recs += (unsigned)g_soft_hist[i].k[k].n;
            *bytes += (size_t)g_soft_hist[i].k[k].cap * sizeof(SoftRecRef);
        }
        *bytes += g_soft_hist[i].cap;
    }
}

static void soft_hist_put(int car, const unsigned char *rec, int size) {
    SoftHist *h;
    SoftKey *sk = 0;
    float t;
    int idx = car + 2, key, k, at;
    if (idx < 0 || size < 8 || rec[1] == SOFT_REC_MARK) return;
    if (idx >= g_soft_hist_n) {
        int n = idx + 1 > 2 * g_soft_hist_n ? idx + 1 : 2 * g_soft_hist_n;
        SoftHist *grown = realloc(g_soft_hist, (size_t)n * sizeof(SoftHist));
        if (!grown) return;
        memset(grown + g_soft_hist_n, 0, (size_t)(n - g_soft_hist_n) * sizeof(SoftHist));
        g_soft_hist = grown;
        g_soft_hist_n = n;
    }
    h = &g_soft_hist[idx];
    key = SPIN_SOFT_KEY(rec);
    for (k = 0; k < h->nk && !sk; k++) {
        if (h->k[k].key == key) sk = &h->k[k];
    }
    if (!sk) {
        if (h->nk >= h->capk) {
            int cap = h->capk ? 2 * h->capk : 16;
            SoftKey *grown = realloc(h->k, (size_t)cap * sizeof(SoftKey));
            if (!grown) return;
            h->k = grown;
            h->capk = cap;
        }
        sk = &h->k[h->nk++];
        memset(sk, 0, sizeof(*sk));
        sk->key = key;
    }
    if (h->used + (size_t)size > h->cap) {
        size_t cap = h->cap ? 2 * h->cap : 4096;
        unsigned char *grown;
        while (cap < h->used + (size_t)size) cap *= 2;
        if (!(grown = realloc(h->pool, cap))) return;
        h->pool = grown;
        h->cap = cap;
    }
    if (sk->n >= sk->cap) {
        int cap = sk->cap ? 2 * sk->cap : 16;
        SoftRecRef *grown = realloc(sk->e, (size_t)cap * sizeof(SoftRecRef));
        if (!grown) return;
        sk->e = grown;
        sk->cap = cap;
    }
    memcpy(h->pool + h->used, rec, (size_t)size);
    memcpy(&t, rec + 4, sizeof(t));
    at = sk->n;
    while (at > 0 && sk->e[at - 1].t > t) at--;
    memmove(sk->e + at + 1, sk->e + at, (size_t)(sk->n - at) * sizeof(SoftRecRef));
    sk->e[at].t = t;
    sk->e[at].off = (int)h->used;
    sk->e[at].size = size;
    sk->n++;
    h->used += (size_t)size;
}

/* spin.h SpinSoftGet: car's record of the key at the time t (the last at or before it), the next one and the share of
   the way to it (0 when they are further apart than SOFT_REC_SPAN). */
static int soft_hist_get(void *ctx, int car, int key, float t, const unsigned char **a, int *asize, const unsigned char **b, int *bsize, float *f) {
    const SoftHist *h;
    const SoftKey *sk = 0;
    int k, lo, hi;
    (void)ctx;
    *a = *b = 0;
    *asize = *bsize = 0;
    *f = 0;
    if (car + 2 < 0 || car + 2 >= g_soft_hist_n) return 0;
    h = &g_soft_hist[car + 2];
    for (k = 0; k < h->nk && !sk; k++) {
        if (h->k[k].key == key) sk = &h->k[k];
    }
    if (!sk || !sk->n || sk->e[0].t > t) return 0;
    lo = 0;
    hi = sk->n - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (sk->e[mid].t <= t) lo = mid;
        else hi = mid - 1;
    }
    *a = h->pool + sk->e[lo].off;
    *asize = sk->e[lo].size;
    if (lo + 1 < sk->n) {
        float span = sk->e[lo + 1].t - sk->e[lo].t;
        *b = h->pool + sk->e[lo + 1].off;
        *bsize = sk->e[lo + 1].size;
        if (span > 0.0f && span <= SOFT_REC_SPAN) *f = (t - sk->e[lo].t) / span;
        if (*f > 1.0f) *f = 1.0f;
    }
    return 1;
}

/* spin.h SpinSoftPut: a record of the live drawing, kept and recorded. */
static void soft_rec_put(void *ctx, int car, const unsigned char *rec, int size) {
    (void)ctx;
    soft_hist_put(car, rec, size);
    if (car >= 0 && rp_rec_live() && rp_rec_slot(car) >= 0) replay_soft(g_clock, rp_rec_slot(car), rec, size);
}

static int fx_car_of_slot(int slot);

/* A file's piece of a record (REPLAY_EV_SOFT): put together by slot, then kept for its car (or the file's marker). */
static void soft_rec_piece(int slot, const unsigned char *p, int size) {
    SoftAsm *s;
    int idx, count, room = REPLAY_SOFT_PIECE;
    if (slot < 0 || slot > 255 || size < 3) return;
    if (!g_soft_asm && !(g_soft_asm = calloc(256, sizeof(SoftAsm)))) return;
    s = &g_soft_asm[slot];
    idx = p[1] >> 4;
    count = p[1] & 15;
    if (!count || idx >= count || size - 2 > room) return;
    if (s->seq != p[0] || s->count != count) {
        s->seq = p[0];
        s->count = count;
        s->have = 0;
        s->size = 0;
    }
    memcpy(s->b + idx * room, p + 2, (size_t)(size - 2));
    if (idx == count - 1) s->size = idx * room + size - 2;
    s->have |= 1u << idx;
    if (s->have != (1u << count) - 1u || s->size < 8) return;
    if (s->b[1] == SOFT_REC_MARK) g_soft_tl = 1;
    else soft_hist_put(fx_car_of_slot(slot), s->b, s->size);
    s->have = 0;
    s->count = 0;
}

/* A car's wheels drawn with its hubs at the time drawn: the shift along the car and the turn for the pulled suspension;
   fold (a car drawn without the full physics: the AI's model, a replay) also moves the wheels by the shift, turns them
   by the toe and has them drawn with the camber (spin.h SpinWheels). */
static void hub_draw(int car, SpinWheels *wh, int fold) {
    const HubEntry *e = hub_hist_at(car, rp_on() ? (float)replay_time() : g_clock);
    int w, k;
    memset(wh->hub_z, 0, sizeof(wh->hub_z));
    memset(wh->hub_toe, 0, sizeof(wh->hub_toe));
    memset(wh->hub_cam, 0, sizeof(wh->hub_cam));
    wh->hub_fold = 0;
    if (!e) return;
    wh->hub_fold = fold;
    for (w = 0; w < 4; w++) {
        if (e->set[w] == 0) continue;
        wh->hub_z[w] = e->shift[w][2];
        wh->hub_toe[w] = e->turn[w][0];
        wh->hub_cam[w] = e->turn[w][1];
        if (!fold) continue;
        for (k = 0; k < 3; k++) wh->offset[w][k] += e->shift[w][k];
        wh->steer[w] += e->turn[w][0];
    }
}

int race_test_hub_line(int car, char *out, size_t cap) {
    SpinWheels wh;
    float spin[4], c[4][3], r, drag = port_value(PORT_HUB_DRAG_FROM) - port_value(PORT_HUB_DAMAGE_FROM),
                               lock = port_value(PORT_HUB_LOCK_FROM) - port_value(PORT_HUB_DAMAGE_FROM);
    int w, k, body = car == 0 ? 0 : ai_body(car - 1), tread[4] = {0, 0, 0, 0};
    size_t n;
    if (!g_active || (car > 0 && (car - 1 >= ai_count() || !ai_present(car - 1)))) return 0;
    memset(&wh, 0, sizeof(wh));
    if (car == 0) {
        ReplayView rv;
        phys_wheel_spin(spin);
        if (rp_view(-1, &rv)) {
            rp_wheels(&rv, wh.steer, wh.roll, wh.offset);
            memcpy(spin, rv.wheel, sizeof(spin));
        } else {
            phys_wheels(wh.steer, wh.roll, wh.offset);
            wh.full = phys_wheel_axes(wh.axle, wh.up);
        }
    } else {
        car_ai_wheels(car - 1, wh.steer, wh.roll, wh.offset);
        ai_wheel_spin(car - 1, spin, tread);
    }
    hub_draw(car, &wh, !wh.full);
    for (w = 0; w < 4; w++) {
        if (!spin_body_wheel_geom(body, w, c[w], &r)) memset(c[w], 0, sizeof(c[w]));
        for (k = 0; k < 3; k++) c[w][k] += wh.offset[w][k];
    }
    n = (size_t)snprintf(out, cap, "hublog: t %.2f%s car %d wheelbase L %.3f R %.3f track F %.3f R %.3f FL at (%.2f %.2f %.2f) spin %.1f %.1f %.1f %.1f", rp_on() ? replay_time() : g_clock, rp_on() ? " (replay)" : "",
                         car, c[2][2] - c[0][2], c[3][2] - c[1][2], c[0][0] - c[1][0], c[2][0] - c[3][0], c[0][0], c[0][1], c[0][2], spin[0], spin[1], spin[2],
                         spin[3]);
    {
        const HubEntry *e = hub_hist_at(car, rp_on() ? (float)replay_time() : g_clock);
        if (e && e->semi && n < cap) n += (size_t)snprintf(out + n, cap - n, "; pieces hanging %#x", e->semi);
        if (e && e->cut && n < cap) n += (size_t)snprintf(out + n, cap - n, "; halves torn off %#x", e->cut);
        for (w = 0; e && w < 4 && n < cap; w++) {
            if (e->set[w] == 0) continue;
            n += (size_t)snprintf(out + n, cap - n, "; hub %d shift (%+.3f %+.3f) toe %+.2f camber %+.2f deg set %.2f%s", w, e->shift[w][0],
                                  e->shift[w][2], e->turn[w][0] * 57.29578f, e->turn[w][1] * 57.29578f, e->set[w],
                                  e->set[w] >= lock ? " locked" : e->set[w] > drag ? " rubbing" : "");
        }
    }
    return 1;
}

/* Test word "hubwatch" (port tool, main.c; PORTING "Multiplayer: the sound, the damaged AI cars and their hubs"): AI car
   ai while one of its hubs is moved: each hub's set (locked, rubbing), the hub's changes kept so far, and the AI's line. */
int race_test_hub_watch(int ai, char *out, size_t cap) {
    const HubEntry *e;
    const HubHist *h;
    char dbg[900];
    float drag = port_value(PORT_HUB_DRAG_FROM) - port_value(PORT_HUB_DAMAGE_FROM),
          lock = port_value(PORT_HUB_LOCK_FROM) - port_value(PORT_HUB_DAMAGE_FROM);
    size_t n;
    int w, any = 0;
    if (!g_active || ai < 0 || ai >= ai_count() || !(e = hub_hist_at(1 + ai, g_clock))) return 0;
    for (w = 0; w < 4; w++) any |= e->set[w] > 0;
    if (!any) return 0;
    h = &g_hub_hist[1 + ai + 2];
    n = (size_t)snprintf(out, cap, "hubwatch: t=%.1f ai%d changes %d since %.1f", g_clock, ai, h->n, e->t);
    for (w = 0; w < 4 && n < cap; w++) {
        n += (size_t)snprintf(out + n, cap - n, " %s%.2f%s", w ? "" : "sets ", e->set[w],
                              e->set[w] >= lock ? "L" : e->set[w] > drag ? "R" : "");
    }
    if (n < cap && ai_debug_line(ai, dbg, sizeof(dbg))) snprintf(out + n, cap - n, " | %.200s", dbg);
    return 1;
}

static void dents_take(void) {
    PhysDent pd;
    while (phys_take_dent(&pd)) {
        int car = pd.grid == AI_GRID_PLAYER ? 0 : pd.grid == AI_GRID_SC ? -2 : 1 + pd.grid - AI_GRID_FIELD, k;
        DeformOp op;
        memset(&op, 0, sizeof(op));
        op.type = pd.type;
        op.time = pd.time;
        for (k = 0; k < 3; k++) {
            op.p[k] = pd.p[k];
            op.v[k] = pd.v[k];
        }
        op.len = sqrtf(op.v[2] * op.v[2] + op.v[1] * op.v[1] + op.v[0] * op.v[0]);
        if (pd.type == DEFORM_DENT) {
            /* The game's message (sub_5A5250: class 1, sub-type 7), whatever the car: the point, the vector and the time
               the body orders its operations by. */
            if (car >= 0 && rp_rec_live() && rp_rec_slot(car) >= 0) replay_deform(g_clock, rp_rec_slot(car), op.p, op.v, op.time);
            /* The dent severity of the place hit on the player's HUD (sub_58FB40): the eighth of the turn round the body
               (car space, +x left, +z rear) of (round(atan2(z, x) 4 / pi) + 10) mod 8: 0 front, 1 front left, 2 left,
               3 rear left, 4 rear, 5 rear right, 6 right, 7 front right; 0.35 m or less at least 1, deeper 2. */
            if (car == 0) dent_add(g_zone_dent, op.p, op.len);
        }
        /* The AI cars' bodies with ~Deform AI Cars only (their models keep no tables without it). */
        if (car == 0 || port_on(PORT_DEFORM_AI_CARS)) dent_pend(car, &op);
        if (car >= 0) {
            /* To the other machines when the car is this one's (net.c, protocol 20: the game sends its class 1 events). */
            NetDamage nd;
            memset(&nd, 0, sizeof(nd));
            nd.count = 1;
            nd.op[0].type = (uint8_t)(op.type < 0 || op.type > 2 ? 0 : op.type);
            nd.op[0].time = op.time;
            memcpy(nd.op[0].p, op.p, sizeof(nd.op[0].p));
            memcpy(nd.op[0].v, op.v, sizeof(nd.op[0].v));
            net_damage_local(car, &nd);
        }
    }
    hubs_take();
}

/* Every car's deformation forgotten (a new session: sub_590210 with its first argument 1). */
static void dents_clear(void) {
    phys_dent_clear();
    spin_car_dent_clear(-3);
    g_dent_pend_n = 0;
    hubs_clear();
    soft_hist_clear();
}

/* A replay draws the records of the soft pieces: an instant replay (the live drawing's), a file that carries them. The
   test word "softrerun" (main.c wingshots): the replays run the panels again, as before 25 November 2026. */
static int g_soft_rerun;

void race_test_soft_rerun(int on) {
    g_soft_rerun = on != 0;
}

static int soft_play_on(void) {
    return rp_on() && !g_soft_rerun && (g_rp_instant || g_soft_tl);
}

/* The port's soft pieces (~Soft Pieces): each car drawn, its pose at the time drawn, its pieces hanging (its history)
   and knocked off. */
static void car_ai_pose(int i, float pos[3], float rot[9]);
static void player_shown(float pos[3], float rot[9]);
static void soft_frame(float t) {
    float pos[3], rot[9];
    unsigned gone;
    int i, n = ai_count(), play = soft_play_on(), keep = !rp_on() && replay_recording();
    ReplayView v;
    const HubEntry *e;
    if (!port_on(PORT_SOFT_PIECES) && !port_on(PORT_PART_AIR_TEAR)) return;
    spin_soft_clock(t);
    if (keep && !g_soft_marked && rp_rec_live()) {
        /* The file carries the records (race_replay_map): its marker, a record of group SOFT_REC_MARK (the port's event,
           class 7, slot 255), once the recorder has its first pass. */
        unsigned char mark[8] = {1, SOFT_REC_MARK, 0, 0, 0, 0, 0, 0};
        memcpy(mark + 4, &t, sizeof(t));
        g_soft_marked = replay_soft(g_clock, 255, mark, (int)sizeof(mark));
    }
    /* Each car's pieces stepped on its pose at the time drawn, then what changed recorded (the session records: its
       instant replays draw it); in a replay that has the records, each car's pieces made from them. */
    if (!g_no_player) {
        player_shown(pos, rot);
        gone = rp_view(-1, &v) ? 0x3FFFFu & ~v.parts : phys_parts_gone();
        e = hub_hist_at(0, t);
        spin_use_body(0);
        if (play) {
            spin_car_soft_play(0, t, pos, rot, e ? e->semi : 0, gone, e ? e->cut : 0, soft_hist_get, 0);
        } else {
            spin_car_soft(0, t, pos, rot, e ? e->semi : 0, gone, e ? e->cut : 0);
            if (keep) spin_car_soft_capture(0, t, soft_rec_put, 0);
        }
    }
    for (i = 0; i < n; i++) {
        int body = ai_body(i);
        if (body < 0 || !ai_present(i)) continue;
        car_ai_pose(i, pos, rot);
        gone = rp_view(i, &v) ? 0x3FFFFu & ~v.parts : ai_parts_gone(i);
        e = hub_hist_at(1 + i, t);
        spin_use_body(body);
        if (play) {
            spin_car_soft_play(1 + i, t, pos, rot, e ? e->semi : 0, gone, e ? e->cut : 0, soft_hist_get, 0);
        } else {
            spin_car_soft(1 + i, t, pos, rot, e ? e->semi : 0, gone, e ? e->cut : 0);
            if (keep) spin_car_soft_capture(1 + i, t, soft_rec_put, 0);
        }
    }
    spin_use_body(0);
    {
        /* Port tool (log): every second of the clock while a lattice is on; the records made and kept. */
        static float last_t = -1.0f;
        if (fabsf(t - last_t) >= 1.0f) {
            char line[600];
            unsigned made, made_bytes, kept, rec_us;
            size_t kept_bytes;
            size_t len;
            last_t = t;
            spin_soft_report(line, sizeof(line));
            spin_soft_rec_report(&made, &made_bytes, &rec_us);
            soft_hist_size(&kept, &kept_bytes);
            len = strlen(line);
            if (kept && len < sizeof(line))
                snprintf(line + len, sizeof(line) - len, "; records %u made (%u bytes), %u kept (%u KiB), %.2f ms%s", made, made_bytes, kept,
                         (unsigned)((kept_bytes + 1023) / 1024), (double)rec_us / 1000.0, play ? ", the replay drawn from them" : "");
            if (!strstr(line, " 0 pieces on") || !strstr(line, "(objects 0), 0 panels off") || made) glview_log(line);
        }
    }
}

static void dents_frame(void) {
    float t = rp_on() ? (float)replay_time() : g_clock;
    int i, n = ai_count();
    /* In a replay drawn from the records of the soft pieces, a dent kicks no panel (the records hold what it did). */
    spin_soft_play(soft_play_on());
    for (i = 0; i < g_dent_pend_n; i++) {
        const DentPend *d = &g_dent_pend[i];
        int body = dent_body(d->car), off = 0;
        if (body < 0) continue;
        spin_use_body(body);
        if (d->op.type != DEFORM_DENT) off = spin_car_dent_off(d->car);
        spin_car_dent(d->car, &d->op);
        if (d->op.type != DEFORM_DENT) {
            /* A repair (port tool, the log): the drawn body's vertices away from their rest places before and after. */
            char line[200];
            snprintf(line, sizeof(line), "dents: car %d %s (type %d) at %.2f s: %d vertices of its drawn body off their rest places before, %d after",
                     d->car, d->op.type == DEFORM_REPAIR ? "full repair" : "trim to 7.5 cm", d->op.type, (double)d->op.time, off,
                     spin_car_dent_off(d->car));
            glview_log(line);
        }
        g_dent_seen++;
    }
    g_dent_pend_n = 0;
    for (i = 0; i < g_hub_pend_n; i++) hub_hist_put(g_hub_pend[i].car, &g_hub_pend[i].e);
    g_hub_pend_n = 0;
    /* Each body at the time drawn; the hulls with them (an instant replay going back makes them again too, as the game's
       meshes are one: sub_44AB70). */
    spin_use_body(0);
    spin_car_dent_time(0, t);
    for (i = 0; i < n; i++) {
        int body = ai_body(i);
        if (body < 0) continue;
        spin_use_body(body);
        spin_car_dent_time(1 + i, t);
    }
    if (ai_sc_body() >= 0) {
        spin_use_body(ai_sc_body());
        spin_car_dent_time(-2, t);
    }
    spin_use_body(0);
    phys_dent_time(t);
    soft_frame(t);
    if (g_dent_seen && fabsf(CLK24(g_clock - g_dent_log_t)) >= 1.0f) {
        char line[300], hull[96];
        int cars, ops;
        unsigned bytes;
        g_dent_log_t = g_clock;
        g_dent_seen = 0;
        spin_dent_report(line, sizeof(line));
        phys_dent_stats(&cars, &ops, &bytes);
        snprintf(hull, sizeof(hull), "; hulls: %d cars dented, %d operations kept, %u KiB", cars, ops, (bytes + 1023u) / 1024u);
        if (strlen(line) + strlen(hull) < sizeof(line)) strcat(line, hull);
        glview_log(line);
    }
}

static int fx_car_of_slot(int slot);
static void weather_seed_replayed(const unsigned char *p, int size);

/* The game's events of a playback beyond the effects' (sub_491C60). */
static void rp_event_more(int slot, int kind, const void *data, int size) {
    /* The weather and the clouds' maps act in a file's playback only (sub_5C2470, sub_5C1BB0: not in an instant replay). */
    int file = g_rp_replay_mode && !g_rp_instant;
    if (kind == REPLAY_EV_WEATHER && size >= 14) {
        if (file) weather_replay_state(data);
        return;
    }
    if (kind == REPLAY_EV_WEATHER_SEED) {
        if (file) weather_seed_replayed(data, size);
        return;
    }
    if (kind == REPLAY_EV_SKY && size >= 2) {
        char s[32], r[32];
        const char *p = data;
        size_t a = strnlen(p, (size_t)size);
        if (!file || (int)a + 1 >= size) return;
        str_copy(s, sizeof(s), p);
        str_copy(r, sizeof(r), p + a + 1);
        track_cloud_maps_set(s, r);
        return;
    }
    if (kind == REPLAY_EV_LIGHTNING) {
        /* The track's flash value (flt_B24544): set, read by nothing in 1.255. */
        return;
    }
    if (kind == REPLAY_EV_THUNDER && size >= (int)sizeof(float)) {
        /* The thunder (sub_491C60 class 2, 1): one of the three sounds drawn by the game's rand(), at the byte's volume. */
        float v;
        memcpy(&v, data, sizeof(v));
        sound_thunder(game_rand() % 3 + 1, v);
        return;
    }
    if (kind == REPLAY_EV_REPAIR && size >= (int)(sizeof(float) + sizeof(int))) {
        /* A repair at the stop (class 5, 0 or 1 -> sub_59B3C0 then sub_58FDC0): the dents brought down to 1 and the
           body's trim (sub_58CFC0: its list's operation of type 1, every vertex within 7.5 cm of its rest place),
           whatever the level. Its time: the message's (the game's is the message memory's past the header, undefined). */
        int car = fx_car_of_slot(slot), z;
        DeformOp op;
        if (car < 0 || car > RP_CARS) return;
        for (z = 0; z < 8; z++) g_rp_dent[car][z] = g_rp_dent[car][z] > 1 ? 1 : g_rp_dent[car][z];
        memset(&op, 0, sizeof(op));
        op.type = DEFORM_TRIM;
        op.time = (float)replay_event_time();
        if (car == 0 || port_on(PORT_DEFORM_AI_CARS)) dent_pend(car, &op);
        return;
    }
    if (kind == REPLAY_EV_VEHICLE + 8) {
        /* A car reset in its garage (sub_590210 with its first argument 0: the return to the monitor, the getting in;
           class 1, sub-type 8) read back (sub_491C60 -> sub_58FEB0, as live): the body's full repair (sub_58D010: type 2,
           every vertex at its rest place) and its eight dents at 0. Its time: the payload's float, the reset's clock
           (written past the header after sub_491BB0); the element's time for a port file of before 28 November 2026,
           which had no payload. */
        int car = fx_car_of_slot(slot);
        DeformOp op;
        if (car < 0 || car > RP_CARS) return;
        memset(g_rp_dent[car], 0, sizeof(g_rp_dent[car]));
        memset(&op, 0, sizeof(op));
        op.type = DEFORM_REPAIR;
        op.time = (float)replay_event_time();
        if (size >= (int)sizeof(float)) memcpy(&op.time, data, sizeof(float));
        if (car == 0 || port_on(PORT_DEFORM_AI_CARS)) dent_pend(car, &op);
        return;
    }
    if (kind == REPLAY_EV_HUB) {
        /* A car's hubs (~Hub Damage, the port's event). */
        hub_replayed(fx_car_of_slot(slot), data, size);
        return;
    }
    if (kind == REPLAY_EV_SPARKS && size >= (int)(7 * sizeof(float))) {
        /* A deformation of the body (class 1, 7 -> sub_58FB40), whatever the car: its dent's place, and its body's
           operation (the point and the vector as the message carries them, the key it orders them by; an operation
           already in its list is not done again). */
        const float *d = data;
        int car = fx_car_of_slot(slot), k;
        DeformOp op;
        if (car < 0 || car > RP_CARS) return;
        memset(&op, 0, sizeof(op));
        op.type = DEFORM_DENT;
        op.time = d[6];
        for (k = 0; k < 3; k++) {
            op.p[k] = d[k];
            op.v[k] = d[3 + k];
        }
        op.len = sqrtf(op.v[2] * op.v[2] + op.v[1] * op.v[1] + op.v[0] * op.v[0]);
        dent_add(g_rp_dent[car], d, op.len);
        if (op.len > 0.0f && (car == 0 || port_on(PORT_DEFORM_AI_CARS))) dent_pend(car, &op);
        return;
    }
}

/* Session end (sub_452860): saved for a race or with Save All Replay Sessions. */
static void rp_end(void) {
    if (replay_recording()) replay_end(race_session_is_race(), 0);
}

/* The car the cameras follow: ours, or on the monitor the AI picked in the list. */
static float g_fpos[3], g_frot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, g_fspeed;
static int g_follow_ai = -1;
static int g_monitor_seen; /* the monitor picture was drawn last frame */
static int g_cam_now;      /* camera of the picture being drawn */
/* The game time the steps gave the cameras since their last tick (signed while a replay plays backward), and the lead of
   the followed car's drawn pose at that tick (cameras_frame). */
static float g_cam_pending, g_cam_lead;

/* Test word "watchcar=N" (port tool, the trailer's pictures): the cameras follow AI car N while it is present, in the
   car as at the monitor (-1: the game's choice). */
static int g_test_watch = -1;

void race_test_watch(int ai) {
    g_test_watch = ai;
}

/* Test word "carlog" (port tool, the trailer's pictures: where a car leaves the road): every quarter of a second of a
   session, each car's speed and place (the player's as "car -1"), and the pieces knocked off as they appear. Reads only. */
static int g_test_carlog, g_carlog_frames, g_carlog_pieces;

void race_test_carlog(int on) {
    g_test_carlog = on;
}

void race_test_carlog_frame(void) {
    char line[200];
    int i, n;
    if (!g_test_carlog || !g_active || (g_carlog_frames++ % 15) != 0) return;
    if (g_driving) {
        float p[3], r[9], v[3];
        phys_body(p, r, v);
        snprintf(line, sizeof(line), "carlog: t %.2f car -1 %.1f m/s at %.1f %.2f %.1f", (double)g_clock, (double)sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]),
                 (double)p[0], (double)p[1], (double)p[2]);
        glview_log(line);
    }
    for (i = 0; i < ai_count(); i++) {
        int laps;
        float best, prog, spd, p[3], r[9];
        if (!ai_present(i)) continue;
        car_ai_pose(i, p, r);
        ai_timing(i, &laps, &best, &prog, &spd);
        snprintf(line, sizeof(line), "carlog: t %.2f car %d %.1f m/s at %.1f %.2f %.1f lap %d", (double)g_clock, i, (double)spd, (double)p[0], (double)p[1], (double)p[2], laps);
        glview_log(line);
    }
    n = objects_drawn_count();
    for (i = g_carlog_pieces; i < n; i++) {
        int car, type, index, shadow;
        float p[3], r[9];
        if (!objects_drawn_piece(i, &car, &type, &index, &shadow, p, r)) continue;
        snprintf(line, sizeof(line), "carlog: t %.2f piece %d of car key %d type %d at %.1f %.2f %.1f", (double)g_clock, i, car, type, (double)p[0], (double)p[1], (double)p[2]);
        glview_log(line);
    }
    if (n > g_carlog_pieces) g_carlog_pieces = n;
}

static void follow_set(int monitor) {
    int ai;
    if (g_no_player && (g_watch < 0 || g_watch >= ai_count() || !ai_present(g_watch))) {
        /* No car of our own: the field's first car present (the game's vehicle 0 of the session). */
        int i;
        for (i = 0; i < ai_count() && !ai_present(i); i++) {
        }
        g_watch = i < ai_count() ? i : -1;
    }
    ai = monitor || g_no_player ? g_watch : g_driving ? g_drive_watch : -1;
    if (g_test_watch >= 0 && g_test_watch < ai_count() && ai_present(g_test_watch)) ai = g_test_watch;
    if (g_test_watch == -2) {
        /* "watchcar=hub": the first AI car whose hub is moved (its history, a remote car's from its server too) */
        int i, w;
        for (i = 0; i < ai_count(); i++) {
            const HubEntry *e = ai_present(i) ? hub_hist_at(1 + i, g_clock) : 0;
            for (w = 0; e && w < 4 && !(e->set[w] > 0); w++) {
            }
            if (e && w < 4) {
                ai = i;
                break;
            }
        }
    }
    if (ai >= 0 && ai < ai_count()) {
        int laps;
        float best, prog, p[3], r[9];
        car_ai_pose(ai, g_fpos, g_frot);
        ai_timing(ai, &laps, &best, &prog, &g_fspeed);
        if (!car_ai_rival(ai, p, r, g_fvel)) memset(g_fvel, 0, sizeof(g_fvel));
        if (rp_on()) g_fspeed = sqrtf(g_fvel[0] * g_fvel[0] + g_fvel[1] * g_fvel[1] + g_fvel[2] * g_fvel[2]);
        g_follow_ai = ai;
    } else {
        float p[3], r[9];
        ReplayView v;
        player_shown(g_fpos, g_frot);
        g_fspeed = phys_speed();
        phys_body(p, r, g_fvel);
        if (rp_view(-1, &v)) {
            memcpy(g_fvel, v.vel, sizeof(g_fvel));
            g_fspeed = sqrtf(v.vel[0] * v.vel[0] + v.vel[1] * v.vel[1] + v.vel[2] * v.vel[2]);
        }
        g_follow_ai = -1;
    }
    if (g_follow_ai != g_last_follow) {
        /* Another car: its own .cam (the game reloads the onboard list), the attached camera snaps to it, and
           the onboard index is kept within the new list. The full-size paint of the car left goes. */
        g_last_follow = g_follow_ai;
        g_vc = &g_vc_player;
        if (g_follow_ai >= 0) {
            char veh[PATH_CAP];
            if (apps_ai_file(g_follow_ai, veh, sizeof(veh)) && veh[0]) {
                if (strcmp(g_vc_watch.veh, veh) != 0) load_vehicle_cams(&g_vc_watch, veh, 1);
                if (g_vc_watch.count > 0) g_vc = &g_vc_watch;
            }
        }
        if (g_onboard >= onboard_count()) g_onboard = onboard_count() > 0 ? onboard_count() - 1 : 0;
        g_lc_valid = 0;
        g_eye_valid = 0;
        if (g_follow_ai < 0) spin_focus_release();
    }
    ai_set_watch(monitor || g_drive_watch >= 0 ? g_follow_ai : -1);
}

static void cam_point(const float local[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = g_fpos[k] + g_frot[k] * local[0] + g_frot[3 + k] * local[1] + g_frot[6 + k] * local[2];
}

static void cam_dir(const float local[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = g_frot[k] * local[0] + g_frot[3 + k] * local[1] + g_frot[6 + k] * local[2];
}

static float cam_heading(void) {
    return sim_atan2f(g_frot[6], g_frot[8]);
}

static void add3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[0] + b[0];
    out[1] = a[1] + b[1];
    out[2] = a[2] + b[2];
}

static float dist3(const float a[3], const float b[3]) {
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

static float dot3f(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3f(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

/* ---------- track cameras (spec_cameras 2 and 3) ---------- */

/* Track camera angles: pitch = asin(d.y), heading = pi - atan2(-d.x, -d.z), the convention of the file's
   Orientation (checked against the AIW: the StaticCams of Barcelona_GP look at the track this way). */
static void track_dir(float pitch, float head, float d[3]) {
    d[0] = -sim_cosf(pitch) * sim_sinf(head);
    d[1] = sim_sinf(pitch);
    d[2] = sim_cosf(pitch) * sim_cosf(head);
}

static void track_angles(const float d[3], float *pitch, float *head) {
    *pitch = sim_asinf(sim_fmaxf(-1.0f, sim_fminf(1.0f, d[1])));
    *head = (d[0] == 0 && d[2] == 0) ? 0 : 3.14159265f - sim_atan2f(-d[0], -d[2]);
}

/* MovementPath: cumulative chords from the first point; the useful length stops at the third from last point. */
static float path_length(const TrackCam *c) {
    float len = 0;
    int i;
    for (i = 1; i <= c->path_count - 3; i++) len += dist3(c->path[i], c->path[i - 1]);
    return len;
}

/* From the second point (t = 0) to the next-to-last (t = length). Chord i (P_i to P_i+1) carries the uniform
   Catmull-Rom piece on P_i .. P_i+3, which runs from P_i+1 to P_i+2. */
static void path_point(const TrackCam *c, float t, float out[3]) {
    int m = c->path_count, i, k;
    float l0 = 0;
    if (m < 4) {
        memcpy(out, c->pos, 3 * sizeof(float));
        return;
    }
    if (t < 0) {
        memcpy(out, c->path[1], 3 * sizeof(float));
        return;
    }
    if (t >= path_length(c)) {
        memcpy(out, c->path[m - 2], 3 * sizeof(float));
        return;
    }
    for (i = 0; i <= m - 4; i++) {
        float seg = dist3(c->path[i + 1], c->path[i]);
        if (t < l0 + seg || i == m - 4) {
            float u = seg > 1e-6f ? sim_fmaxf(0.0f, sim_fminf(1.0f, (t - l0) / seg)) : 0, u2 = u * u, u3 = u2 * u;
            float w0 = -u3 + 2.0f * u2 - u, w1 = 3.0f * u3 - 5.0f * u2 + 2.0f, w2 = -3.0f * u3 + 4.0f * u2 + u, w3 = u3 - u2;
            for (k = 0; k < 3; k++) {
                out[k] = 0.5f * (w0 * c->path[i][k] + w1 * c->path[i + 1][k] + w2 * c->path[i + 2][k] + w3 * c->path[i + 3][k]);
            }
            return;
        }
        l0 += seg;
    }
}

/* Aim point of the track cameras (spec_cameras 3.2): the followed car's position through a critically damped
   spring (sqrt 10 rad/s) with a 0.8 m dead zone, a lateral lead and a push away from the camera's foot. */
static float g_aim_s[3], g_aim_w[3], g_aim_f[3], g_aim_pp[3], g_aim_vp[3];
static int g_aim_car = -3;

static void aim_update(float dt) {
    float p[3], v[3], e[3], acc[3], lead[3], dv[3];
    float adt = fabsf(dt), along, an;
    int k;
    memcpy(p, g_fpos, sizeof(p));
    memcpy(v, g_fvel, sizeof(v));
    if (g_tcam_cur >= 0) {
        /* Within 0.1 |V| of the camera's foot, the point is pushed out radially by about 0.1 |V| m. */
        const float *c = g_tcam[g_tcam_cur].now;
        float dx = p[0] - c[0], dz = p[2] - c[2], d2 = dx * dx + dz * dz, vv = dot3f(v, v);
        if (sqrtf(d2) < 0.1f * sqrtf(vv)) {
            float f = sqrtf(0.01f * vv / (d2 + 0.001f));
            p[0] += dx * f;
            p[2] += dz * f;
        }
    }
    for (k = 0; k < 3; k++) {
        e[k] = g_frot[k];
        dv[k] = v[k] - g_aim_vp[k];
    }
    along = dot3f(e, dv);
    for (k = 0; k < 3; k++) acc[k] = adt > 1e-6f ? e[k] * along / adt : 0;
    an = sqrtf(dot3f(acc, acc));
    for (k = 0; k < 3; k++) lead[k] = 1.1f * (an > 60.0f ? acc[k] * 60.0f / an : acc[k]);
    if (g_aim_car != g_follow_ai) {
        g_aim_car = g_follow_ai;
        memcpy(g_aim_s, p, sizeof(p));
        memcpy(g_aim_w, v, sizeof(v));
        memset(g_aim_f, 0, sizeof(g_aim_f));
    } else if (adt > 0) {
        int n = (int)(100.0f * adt) + 1, j;
        float tau = dt / (float)n, at = fabsf(tau);
        for (j = 1; j <= n; j++) {
            float pj[3], vj[3], err[3], len, dw[3], keep;
            for (k = 0; k < 3; k++) {
                pj[k] = g_aim_pp[k] + (p[k] - g_aim_pp[k]) * (float)j / (float)n;
                vj[k] = g_aim_vp[k] + (v[k] - g_aim_vp[k]) * (float)j / (float)n;
                err[k] = pj[k] - g_aim_s[k];
            }
            len = sqrtf(dot3f(err, err));
            if (len > 25.0f) {
                memcpy(g_aim_s, p, sizeof(p));
                memcpy(g_aim_w, v, sizeof(v));
                break;
            }
            keep = len > 1e-6f ? sim_fmaxf(0.0f, len - 0.8f) / len : 0;
            for (k = 0; k < 3; k++) {
                err[k] *= keep;
                g_aim_f[k] += 10.0f * at * (lead[k] - g_aim_f[k]);
                dw[k] = 10.0f * tau * err[k] + 2.0f * 3.16227766f * at * (vj[k] - g_aim_w[k]) + at * g_aim_f[k];
                g_aim_s[k] += tau * (g_aim_w[k] + 0.5f * dw[k]);
                g_aim_w[k] += dw[k];
            }
        }
    }
    memcpy(g_aim_pp, p, sizeof(p));
    memcpy(g_aim_vp, v, sizeof(v));
}

static int group_has(int bits) {
    int i;
    for (i = 0; i < g_tcam_count; i++) {
        if (g_tcam[i].groups & bits) return 1;
    }
    return 0;
}

/* Least |p - A|^2 - R^2 among the cameras of the current group mask: TrackingCams then StaticCams, the first
   on a tie. No radius test: a camera is always chosen. -1 when the mask holds none (the current one stays). */
static int tcam_pick(void) {
    float best = 1e30f;
    int i, pick = -1;
    for (i = 0; i < g_tcam_count; i++) {
        const TrackCam *c = &g_tcam[i];
        float d = dist3(g_fpos, c->act), f = d * d - c->act_radius * c->act_radius;
        if (!(c->groups & g_tmask)) continue;
        if (f < best) {
            best = f;
            pick = i;
        }
    }
    return pick;
}

static void tcam_activate(int i) {
    TrackCam *c;
    if (i < 0 || i >= g_tcam_count) return;
    c = &g_tcam[i];
    g_tcam_cur = i;
    if (c->tracking) {
        g_tc_t = 0;
        g_tc_dir = 1;
        g_tc_path_init = 0;
        c->look[0] = c->ori[0];
        c->look[1] = c->ori[1];
        g_tc_reset = 1;
    }
}

/* Flags1 & 4 on a StaticCam: a car passing within 15.8 m at more than 35 m/s shakes it. */
static void tcam_shake(float dt) {
    TrackCam *c = g_tcam_cur >= 0 ? &g_tcam[g_tcam_cur] : 0;
    float best = -1, adt = fabsf(dt);
    int i, k;
    if (!c || c->tracking || !(c->flags & 4)) return;
    {
        float p[3], r[9], v[3];
        phys_body(p, r, v);
        if (g_driving) {
            float d2 = (p[0] - c->now[0]) * (p[0] - c->now[0]) + (p[1] - c->now[1]) * (p[1] - c->now[1]) + (p[2] - c->now[2]) * (p[2] - c->now[2]);
            if (d2 < 250.0f && dot3f(v, v) > 1225.0f) best = d2;
        }
        for (i = 0; best < 0 && i < ai_count(); i++) {
            if (car_ai_rival(i, p, r, v)) {
                float d2 = (p[0] - c->now[0]) * (p[0] - c->now[0]) + (p[1] - c->now[1]) * (p[1] - c->now[1]) + (p[2] - c->now[2]) * (p[2] - c->now[2]);
                if (d2 < 250.0f && dot3f(v, v) > 1225.0f) best = d2;
            }
        }
    }
    if (best >= 0) {
        float kappa = 1.0f - best / 250.0f, amp = sim_fminf(0.5f, 0.5f * kappa * adt) * adt;
        if (!c->shake_on) {
            c->shake_base[0] = c->look[0];
            c->shake_base[1] = c->look[1];
            c->shake_on = 1;
        }
        for (k = 0; k < 2; k++) c->look[k] = c->shake_base[k] + ((game_rand() & 1) ? amp : -amp);
    } else if (c->shake_on) {
        c->look[0] = c->shake_base[0];
        c->look[1] = c->shake_base[1];
        c->shake_on = 0;
    }
}

/* The current TrackingCam: along its path, then aimed at the smoothed point (TrackingRate 0 = at once). */
static void tcam_update(float dt) {
    TrackCam *c = g_tcam_cur >= 0 ? &g_tcam[g_tcam_cur] : 0;
    float adt = fabsf(dt), aim[3], d[3], dist, pitch, head;
    int k;
    if (!c) return;
    if (!c->tracking) {
        if (!c->shake_on) {
            c->look[0] = c->ori[0];
            c->look[1] = c->ori[1];
        }
        memcpy(c->now, c->pos, sizeof(c->now));
        return;
    }
    if (c->path_count >= 4) {
        float len = path_length(c);
        if (c->flags & 2) {
            if (!g_tc_path_init) {
                float a[3], b[3];
                path_point(c, 0, a);
                path_point(c, len, b);
                g_tc_dir = dist3(g_aim_s, b) < dist3(g_aim_s, a) ? -1 : 1;
                g_tc_t = g_tc_dir < 0 ? len : 0;
                g_tc_path_init = 1;
            } else {
                g_tc_t += c->move_rate * sqrtf(dot3f(g_fvel, g_fvel)) * (float)g_tc_dir * adt;
            }
        } else {
            g_tc_t += c->move_rate * adt;
            g_tc_path_init = 1;
        }
        g_tc_t = sim_fmaxf(0.0f, sim_fminf(len, g_tc_t));
        path_point(c, g_tc_t, c->now);
    } else {
        memcpy(c->now, c->pos, sizeof(c->now));
    }
    add3(g_aim_s, c->offset, aim);
    for (k = 0; k < 3; k++) d[k] = aim[k] - c->now[k];
    dist = sim_fmaxf(0.001f, sqrtf(dot3f(d, d)));
    for (k = 0; k < 3; k++) d[k] /= dist;
    c->zoom = (c->flags & 1) ? sim_fmaxf(0.1f, sim_fminf(1.0f, 35.0f / dist)) : 1.0f;
    track_angles(d, &pitch, &head);
    if (g_tc_reset || c->track_rate <= 0) {
        c->look[0] = pitch;
        c->look[1] = head;
        g_tc_reset = 0;
    } else {
        int n = (int)(512.0f * adt) + 1;
        float kk = c->track_rate * adt / (float)n;
        if (kk >= 1.0f) {
            c->look[0] = pitch;
            c->look[1] = head;
        } else {
            /* Spherical blend of the view direction by s = 1 - (1 - k)^n. */
            float s = 1.0f - sim_powf(1.0f - kk, (float)n), a[3], th, r[3];
            track_dir(c->look[0], c->look[1], a);
            th = sim_acosf(sim_fmaxf(-1.0f, sim_fminf(1.0f, dot3f(a, d))));
            if (th > 1e-5f) {
                float sa = sim_sinf((1.0f - s) * th) / sim_sinf(th), sb = sim_sinf(s * th) / sim_sinf(th);
                for (k = 0; k < 3; k++) r[k] = sa * a[k] + sb * d[k];
                track_angles(r, &c->look[0], &c->look[1]);
            }
        }
    }
}

static int followed_laps(void) {
    if (g_follow_ai >= 0) {
        int laps = 0;
        float best, prog, speed;
        ai_timing(g_follow_ai, &laps, &best, &prog, &speed);
        return laps;
    }
    return g_lap;
}

/* Next trackside mode after m: 1 -> 2 -> 4 -> 8 -> CYCLE (9) -> 1, skipping the groups 2, 4, 8 with no camera. */
static int next_tmode(int m) {
    static const int order[5] = {1, 2, 4, 8, 9};
    int i, k;
    for (i = 0; i < 5 && order[i] != m; i++) {
    }
    for (k = 1; k <= 5; k++) {
        int n = order[(i + k) % 5];
        if (n == 1 || n == 9 || group_has(n)) return n;
    }
    return 1;
}

static void say_tmode(void);

/* Every step while the view is on the track's cameras (spec_cameras 2, 3.1). */
static void trackside_step(float dt) {
    int laps;
    if (g_tcam_count <= 0) return;
    /* CYCLE: the group mask moves on at each line crossing of the followed car. */
    laps = followed_laps();
    if (g_tmode == 9 && g_tcycle_laps >= 0 && laps != g_tcycle_laps && group_has(2 | 4 | 8)) {
        int m = g_tmask;
        do {
            m = m >= 8 ? 1 : m << 1;
        } while (m != 1 && !group_has(m));
        if (m != g_tmask) {
            g_tmask = m;
            if (g_tcam_cur >= 0) tcam_activate(g_tcam_cur);
        }
    }
    g_tcycle_laps = laps;
    if (g_cam_held) {
        /* The script's camera stays. */
    } else if (g_spectator) {
        if (g_spec_pending) {
            g_spec_pending = 0;
            if (g_spec_presses <= 1) {
                int p = tcam_pick();
                if (p >= 0 && p != g_tcam_cur) tcam_activate(p);
            } else if (g_tcam_tracking > 0) {
                /* The next TrackingCam in file order. From a StaticCam its rank among the StaticCams is used. */
                int r = g_tcam_cur < 0 ? -1 : g_tcam_cur < g_tcam_tracking ? g_tcam_cur : g_tcam_cur - g_tcam_tracking;
                tcam_activate((r + 1) % g_tcam_tracking);
            }
        }
    } else {
        int p = tcam_pick();
        if (p >= 0 && p != g_tcam_cur) tcam_activate(p);
    }
    if (g_tcam_cur < 0) tcam_activate(0);
    tcam_shake(dt);
    aim_update(dt);
    if (!g_spectator) tcam_update(dt);
}

static void trackside_view(float *eye, float *target, float *fov) {
    const TrackCam *c;
    float d[3];
    int k;
    if (g_tcam_cur < 0) trackside_step(0);
    c = &g_tcam[g_tcam_cur < 0 ? 0 : g_tcam_cur];
    memcpy(eye, c->now, 3 * sizeof(float));
    track_dir(c->look[0], c->look[1], d);
    for (k = 0; k < 3; k++) target[k] = eye[k] + d[k] * 10.0f;
    /* Fov=(a, b): b is the vertical angle, a follows the picture's aspect; Flags1 & 1 zooms. */
    *fov = c->fov[1] * (c->flags & 1 ? c->zoom : 1.0f);
}

/* ---------- vehicle cameras (spec_cameras 4) ---------- */

static int swingman_barred(void);

/* The car-frame direction of an attached camera: heading 0 looks ahead (-z), positive heading turns to +x
   (left), positive pitch up; the bank turns the up vector about that direction. */
/* Car-frame rotation of a rotation vector (axis x angle), applied to v. */
static void rotate_by(const float r[3], const float v[3], float out[3]) {
    float a = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]), k[3], kv[3], d;
    int i;
    if (a < 1e-9f) {
        memcpy(out, v, 3 * sizeof(float));
        return;
    }
    for (i = 0; i < 3; i++) k[i] = r[i] / a;
    cross3f(k, v, kv);
    d = dot3f(k, v);
    for (i = 0; i < 3; i++) out[i] = v[i] * sim_cosf(a) + kv[i] * sim_sinf(a) + k[i] * d * (1.0f - sim_cosf(a));
}

static int view_cam(void);

/* Driver's head (spec_reglages C.3): on the player's own cockpit view only, its displacement and rotation. */
static int head_now(int cam, float dp[3], float dr[3]) {
    if (cam != CAM_COCKPIT || g_follow_ai >= 0 || !g_driving) {
        memset(dp, 0, 3 * sizeof(float));
        memset(dr, 0, 3 * sizeof(float));
        return 0;
    }
    return phys_head_offset(dp, dr);
}

static void attached_axes(const LocalCam *c, float f[3], float u[3]) {
    float p = c->ori[0] + g_look_pitch, h = c->ori[1] - g_look_yaw, b = c->ori[2];
    float fl[3], ul[3], rl[3], u0[3], dp[3], dr[3];
    int k;
    fl[0] = sim_cosf(p) * sim_sinf(h);
    fl[1] = sim_sinf(p);
    fl[2] = -sim_cosf(p) * sim_cosf(h);
    u0[0] = -sim_sinf(p) * sim_sinf(h);
    u0[1] = sim_cosf(p);
    u0[2] = sim_sinf(p) * sim_cosf(h);
    cross3f(fl, u0, rl);
    for (k = 0; k < 3; k++) ul[k] = u0[k] * sim_cosf(b) + rl[k] * sim_sinf(b);
    /* The cockpit's base orientation turns with the head, and with the cockpit's vibration (spec_retros_cockpit 6, 7:
       the car, then the head, then the vibration, then OrientationOffset). */
    if (c == local_cam("COCKPIT") && view_cam() == CAM_COCKPIT) {
        float t[3];
        rotate_by(g_vib_rot, fl, t);
        memcpy(fl, t, sizeof(t));
        rotate_by(g_vib_rot, ul, t);
        memcpy(ul, t, sizeof(t));
        if (head_now(view_cam(), dp, dr)) {
            rotate_by(dr, fl, t);
            memcpy(fl, t, sizeof(t));
            rotate_by(dr, ul, t);
            memcpy(ul, t, sizeof(t));
        }
    }
    cam_dir(fl, f);
    cam_dir(ul, u);
}

/* World angles of a view: pitch = asin(f.y), heading = atan2(f.x, f.z), bank from the level up vector. */
static void level_up(float pitch, float head, float u0[3]) {
    u0[0] = -sim_sinf(pitch) * sim_sinf(head);
    u0[1] = sim_cosf(pitch);
    u0[2] = -sim_sinf(pitch) * sim_cosf(head);
}

static void view_dir(float pitch, float head, float f[3]) {
    f[0] = sim_cosf(pitch) * sim_sinf(head);
    f[1] = sim_sinf(pitch);
    f[2] = sim_cosf(pitch) * sim_cosf(head);
}

static void attached_target(const LocalCam *c, float out[3]) {
    float f[3], u[3], u0[3], r0[3];
    attached_axes(c, f, u);
    out[0] = sim_asinf(sim_fmaxf(-1.0f, sim_fminf(1.0f, f[1])));
    out[1] = sim_atan2f(f[0], f[2]);
    level_up(out[0], out[1], u0);
    cross3f(f, u0, r0);
    out[2] = sim_atan2f(dot3f(u, r0), dot3f(u, u0));
}

static const LocalCam *attached_cam(int cam) {
    return cam == CAM_COCKPIT ? local_cam("COCKPIT") : cam == CAM_NOSE ? local_cam("NOSECAM") : cam == CAM_TV_COCKPIT ? local_cam("TVCOCKPIT") : onboard_cam(g_onboard);
}

/* A vehicle camera's far plane (spec_reglages 4.1): CamMan::Init puts the far plane of the scene's view MAINVIEW into
   the cameras of every vehicle loaded and of the camera set (sub_475FD0, sub_434370), each keeping only its own near
   plane; the .cam's far plane stays only in a scene without that view. Auto Detail Framerate's f applies on top. */
static float vehicle_cam_far(const LocalCam *c) {
    float f = track_main_view_far();
    return f > 0.0f ? f : c->clip[1];
}

static int view_cam(void) {
    return g_camera == CAM_SWINGMAN && swingman_barred() ? CAM_TV_COCKPIT : g_camera;
}

/* OrientationRate per axis (1/s): an exponential approach, snapped when the camera becomes current. A pitch or
   heading rate of 0 freezes that angle; a bank rate of 0 keeps the horizon level. */
static void attached_step(float dt) {
    int cam = view_cam(), k;
    const LocalCam *c;
    float target[3];
    if (cam != CAM_COCKPIT && cam != CAM_NOSE && cam != CAM_TV_COCKPIT && cam != CAM_ONBOARD) return;
    c = attached_cam(cam);
    if (!c) return;
    attached_target(c, target);
    if (!g_lc_valid) {
        memcpy(g_lc_ang, target, sizeof(g_lc_ang));
        g_lc_valid = 1;
    } else {
        for (k = 0; k < 3; k++) {
            if (c->rate[k] > 0) g_lc_ang[k] = wrap_angle(smooth_angle(g_lc_ang[k], target[k], c->rate[k], dt));
        }
    }
    if (c->rate[2] <= 0) g_lc_ang[2] = 0;
}

/* Base point: Eyepoint for the cockpit, CameraTarget + TVOffset for the TV cockpit, CameraTarget otherwise;
   then PositionOffset in the car frame, and Radius back along the view. */
static void attached_view(int cam, float eye[3], float target[3], float up[3]) {
    const LocalCam *c = attached_cam(cam);
    float local[3], f[3], u0[3], r0[3];
    int k;
    if (!c) c = local_cam("COCKPIT");
    if (!g_lc_valid) attached_step(0);
    if (cam == CAM_COCKPIT) {
        /* Eyepoint moved by the head and the seat (Seat Adjustment Up and Aft, sub_58E2B0), then PositionOffset turned
           with the head and the vibration (spec_retros_cockpit 7). */
        float dp[3], dr[3], off[3], off0[3], eye0[3];
        head_now(cam, dp, dr);
        rotate_by(g_vib_rot, c->pos, off0);
        rotate_by(dr, off0, off);
        add3(g_eyepoint, dp, eye0);
        /* The seat (sub_58E2B0, spec_commandes 8): (0, Up, Aft) in the car's axes. */
        eye0[1] += g_seat[1];
        eye0[2] += g_seat[0];
        add3(eye0, off, local);
    } else if (cam == CAM_TV_COCKPIT) {
        float base[3];
        add3(g_cam_target, g_tv_offset, base);
        add3(base, c->pos, local);
    } else {
        add3(g_cam_target, c->pos, local);
    }
    view_dir(g_lc_ang[0], g_lc_ang[1], f);
    level_up(g_lc_ang[0], g_lc_ang[1], u0);
    cross3f(f, u0, r0);
    for (k = 0; k < 3; k++) up[k] = u0[k] * sim_cosf(g_lc_ang[2]) + r0[k] * sim_sinf(g_lc_ang[2]);
    /* Glances after the OrientationRate smoothing, in the camera's frame: heading toward the picture's right,
       then pitch up, then roll (the top toward the right). They turn the view about the eye. */
    if (g_glance[0] != 0 || g_glance[1] != 0 || g_glance[2] != 0) {
        float r[3], f1[3], r1[3], f2[3], u1[3];
        float cy = sim_cosf(g_glance[1]), sy = sim_sinf(g_glance[1]), cp = sim_cosf(g_glance[0]), sp = sim_sinf(g_glance[0]);
        float cr = sim_cosf(g_glance[2]), sr = sim_sinf(g_glance[2]);
        cross3f(up, f, r);
        for (k = 0; k < 3; k++) {
            f1[k] = f[k] * cy + r[k] * sy;
            r1[k] = r[k] * cy - f[k] * sy;
        }
        for (k = 0; k < 3; k++) {
            f2[k] = f1[k] * cp + up[k] * sp;
            u1[k] = up[k] * cp - f1[k] * sp;
        }
        for (k = 0; k < 3; k++) {
            f[k] = f2[k];
            up[k] = u1[k] * cr + r1[k] * sr;
        }
    }
    cam_point(local, eye);
    /* The cockpit's vibration moves the eye along the world's axes (sub_58E2B0, spec_retros_cockpit 6). */
    if (cam == CAM_COCKPIT) add3(eye, g_vib_world, eye);
    for (k = 0; k < 3; k++) {
        eye[k] -= c->radius * f[k];
        target[k] = eye[k] + f[k] * 10.0f;
    }
}

/* ---------- the five camera commands (spec_cameras 1) ---------- */

static void set_vehicle_view(int cam) {
    if (cam != g_camera) {
        g_lc_valid = 0;
        g_eye_valid = 0;
    }
    g_camera = cam;
    g_vcam = cam;
    if (cam == CAM_NOSE) g_drive_k = 0;
    else if (cam == CAM_COCKPIT) g_drive_k = 1;
    else if (cam == CAM_TV_COCKPIT) g_drive_k = 2;
}

/* The free view on or off (sub_436970): angles, speeds and offsets back to zero, the field of view the camera's. */
static void free_view_set(int on) {
    g_free = on;
    memset(g_free_ang, 0, sizeof(g_free_ang));
    memset(g_free_spd, 0, sizeof(g_free_spd));
    memset(g_free_off, 0, sizeof(g_free_off));
    g_free_zoom = 1.0f;
}

/* Leaving the spectator mode: Driving, Onboard, Swingman, Tracking and the watched car's commands turn the free view
   off too (spec_commandes 10.4). */
static void leave_spectator(void) {
    g_spectator = g_spec_pending = g_spec_presses = 0;
    g_drone = 0;
    free_view_set(0);
}

/* The drone camera flies (port choice ~Drone Camera): set by its command, in the spectator mode on the track's cameras;
   any other camera ends it. */
static int drone_on(void) {
    return g_drone && g_spectator && g_camera == CAM_TRACKSIDE;
}

/* The lens the drone camera takes behind the car: the swingman's. */
static float drone_return_fov(void) {
    const LocalCam *c = local_cam("SWINGMAN");
    return c ? attached_vfov(c->fov) : 0.0f;
}

/* The drone camera started from the view shown last (prepare_view: g_dv_*), or, before any, from behind the watched car. */
static void drone_begin(void) {
    if (!g_dv_ok) {
        float b[3] = {g_frot[6], 0.0f, g_frot[8]}, len = sqrtf(b[0] * b[0] + b[2] * b[2]);
        int k;
        if (len < 1e-4f) b[0] = 0, b[2] = len = 1.0f;
        for (k = 0; k < 3; k++) {
            g_dv_eye[k] = g_fpos[k] + b[k] / len * 7.0f + (k == 1 ? 2.2f : 0.0f);
            g_dv_target[k] = g_fpos[k] + (k == 1 ? 0.6f : 0.0f);
            g_dv_up[k] = k == 1 ? 1.0f : 0.0f;
            g_dv_vel[k] = 0;
        }
        g_dv_fov = drone_return_fov();
    }
    drone_start(g_dv_eye, g_dv_target, g_dv_up, g_dv_fov, g_dv_vel);
}

/* Spectator Cameras with ~Drone Camera: the drone in place of the track's spectator cameras, track cameras or not. The
   first press starts it at the view shown (no cut), the next ones bring it back behind the watched car. */
static void press_drone(void) {
    if (drone_on()) {
        drone_return(drone_return_fov());
        return;
    }
    if (g_camera != CAM_TRACKSIDE) {
        g_tmode = 1;
        g_tmask = 1;
    }
    g_spectator = 1;
    g_spec_presses = g_spec_pending = 0;
    free_view_set(0);
    g_camera = CAM_TRACKSIDE;
    g_drone = 1;
    drone_begin();
}

/* Driving Cameras: cockpit -> TV cockpit -> nosecam; from the swingman or an onboard, back to the last of them.
   From the track's cameras the same rule applies to the vehicle camera kept. Not while looking back. */
static void press_driving(void) {
    int base = g_camera == CAM_TRACKSIDE ? g_vcam : g_camera;
    if (g_rear_look && g_camera != CAM_TRACKSIDE) return;
    leave_spectator();
    if (base == CAM_NOSE || base == CAM_COCKPIT || base == CAM_TV_COCKPIT) g_drive_k = (g_drive_k + 1) % 3;
    g_lc_valid = 0;
    set_vehicle_view(k_drive_cams[g_drive_k]);
}

/* Onboard Cameras: on an onboard, the next one (back to the first after the last); otherwise the last used. */
static void press_onboard(void) {
    int n = onboard_count();
    if (n <= 0) return;
    leave_spectator();
    if (g_camera == CAM_ONBOARD) g_onboard = (g_onboard + 1) % n;
    else if (g_onboard >= n) g_onboard = n - 1;
    g_lc_valid = 0;
    set_vehicle_view(CAM_ONBOARD);
}

static int followed_in_lane(void);

/* Swingman Camera: one camera; pressing it again does nothing. With "Allow Swingman in Pitlane" off a watched
   car in the pit lane refuses it (ours shows the TV cockpit until it leaves the lane). */
static void press_swingman(void) {
    if (g_camera == CAM_SWINGMAN && !g_spectator) return;
    if (g_follow_ai >= 0 && followed_in_lane() && settings_value("Allow Swingman in Pitlane", 1) < 0.5f) return;
    leave_spectator();
    set_vehicle_view(CAM_SWINGMAN);
}

/* Spectator Cameras: the track's TrackingCams with the view held still; the first press picks as the automatic
   choice would, each further press steps to the next TrackingCam in file order. */
static void press_spectator(void) {
    if (port_on(PORT_DRONE_CAMERA)) {
        press_drone();
        return;
    }
    if (g_tcam_count <= 0) return;
    if (!g_spectator) {
        g_spectator = 1;
        g_spec_presses = 0;
        free_view_set(1);
    }
    g_spec_presses++;
    g_spec_pending = 1;
    if (g_camera != CAM_TRACKSIDE) {
        g_camera = CAM_TRACKSIDE;
        g_tmode = 1;
        g_tmask = 1;
    }
}

static float scoring(const char *key, float fallback);

/* The group's message (sub_43B8E0): "Trackside Camera Group" through the dictionary, at most 70 bytes of it, the messages
   holding it taken out, then " 1", " 2", " 3" or " 4" for the groups 1, 2, 4 and 8 (the exe's own texts), any other
   mode a space and "CYCLE" through the dictionary; level 3. Until 27 November 2026 the port wrote both in English and
   took nothing out. */
static void say_tmode(void) {
    static const char *const k_group[9] = {0, " 1", " 2", 0, " 3", 0, 0, 0, " 4"};
    char text[96];
    size_t n;
    snprintf(text, 71, "%s", lang_tr("Trackside Camera Group"));
    hud_message_remove_containing(text);
    n = strlen(text);
    if (g_tmode >= 1 && g_tmode <= 8 && k_group[g_tmode]) str_copy(text + n, sizeof(text) - n, k_group[g_tmode]);
    else snprintf(text + n, sizeof(text) - n, " %s", lang_tr("CYCLE"));
    say(text);
}

/* Tracking Cameras: every TrackingCam and StaticCam of the group, chosen by the car's position. From another
   view: group 1 with DefaultScoring Trackside1First, else CYCLE. Pressed again: the next group, when the file
   puts cameras in groups 2-4; otherwise nothing (the choice already runs every frame). */
static void press_tracking(void) {
    int was_track = g_camera == CAM_TRACKSIDE;
    if (g_tcam_count <= 0) return;
    leave_spectator();
    if (was_track) {
        if (group_has(2 | 4 | 8)) {
            g_tmode = next_tmode(g_tmode);
            g_tmask = g_tmode == 9 ? 1 : g_tmode;
            if (g_tcam_cur >= 0) tcam_activate(g_tcam_cur);
            say_tmode();
        }
        return;
    }
    g_camera = CAM_TRACKSIDE;
    g_tmode = scoring("Trackside1First", 0) != 0 ? 1 : 9;
    g_tmask = 1;
    g_tcycle_laps = -1;
    g_tcam_cur = -1;
    if (group_has(2 | 4 | 8)) say_tmode();
}

/* The trackside cameras taken without a press (sub_439840(10, 1)): their first mode, no message. */
static void enter_trackside(void) {
    if (g_tcam_count <= 0 || g_camera == CAM_TRACKSIDE) return;
    leave_spectator();
    g_camera = CAM_TRACKSIDE;
    g_tmode = scoring("Trackside1First", 0) != 0 ? 1 : 9;
    g_tmask = 1;
    g_tcycle_laps = -1;
    g_tcam_cur = -1;
}

static void reset_timing(void) {
    g_lap = 0;
    g_lap_start = -1.0f;
    g_last_lap = 0;
    g_sector[0] = g_sector[1] = 0;
    g_cur_sector = 0;
    g_line_clock = -1.0f;
    memset(g_split_now, 0, sizeof(g_split_now));
}

/* The player's stall (sub_482E30 as a landmark): the stall of its pit, pit 0's without one (the game's table bounds the
   index -1 to 0, sub_41B840). */
static int stall_pit(void) {
    return g_spawn_pit >= 0 ? g_spawn_pit : 0;
}

/* ---------- Race control: session phases, the start, pit lane rules and pit stops ---------- */

#define GREEN_DELAY 30.0f   /* non-race sessions go green 30 s in; they end 30 s + duration in */
#define PEN_MAX 6           /* the game's six entries of the score record (spec_penalites 1) */

/* The game's penalty types (sub_466F10 as a landmark): 0 stop/go, 1 drive-through, 2 longest line. */
enum { PEN_STOP_GO, PEN_DRIVE_THROUGH, PEN_LONGEST_LINE };
enum { PIT_NONE, PIT_REQUESTED, PIT_APPROACH, PIT_SERVICE, PIT_LEAVING };
enum { START_STANDING, START_FORMATION, START_ROLLING, START_DEFAULT, START_FAST_ROLLING };

static int g_green;
static float g_green_time;
static int g_start_mode;
static float g_formation_t0;
static float g_lights_t0 = -1.0f;
static float g_green_at;
static int g_left_slot;
/* The multiplayer (net.c, race_net_mode; spec_multijoueur 8.9): 0 offline, 1 the server (its steward decides the session,
   as offline), 2 a client (the steps the game runs only where the session is decided, sub_48B200, are the server's:
   its race control, g_nc, is applied at each step, net_follow). */

static NetControl g_nc;
static int g_nc_on;
static void net_follow(void);
static void net_host_rule(void);
static float g_still_since = -1.0f, g_roll_green = -1.0f;
/* The formation's skip (spec_formation 3.8; sub_48B200, sub_488900, sub_4863B0): the Space key seen (the steward's
   +228, kept until the session starts again), the skip's clock (+212: g_skip 0 none, 1 due at g_skip_at, 2 done) and the
   formation speed Vf (m/s). The reconnaissance laps (spec_formation 3.2; sub_489470, sub_488900 phases 0 and 1): 0 none,
   1 waiting for their start (phase 0), 2 under way (phase 1), 3 over; their start and end clocks. */
static int g_space, g_skip;
static float g_skip_at, g_form_vf = 22.222221f;
static int g_recon;
static float g_recon_t0, g_recon_end;
static float g_test_skip = -1.0f; /* test word "skipform": Space that many s into the formation (2; "skipform=S"), -1 none */
static int g_done;
static float g_speeding;
/* The player's penalties (spec_penalites 2): oldest first, each with its laps left to serve it and its seconds. */
typedef struct Penalty {
    int type, laps, secs;
} Penalty;
static Penalty g_pen[PEN_MAX];
static int g_pen_n;
static float g_fines; /* the fines of the session (score record +0xC4) */
/* The pit lane (sub_560290, sub_560490): may stop there (the pits open to the player at the entry), entered under green
   (no caution at the entry), stopped in it; and the score record's "in the queue at the last crossing". */
static int g_pit_can_stop = 1, g_pit_green = 1, g_pit_stopped;
static int g_pen_queued;
static int g_pit_state;
static float g_pit_request, g_pit_release, g_pit_fuel_t0, g_pit_fuel_from, g_pit_fuel_rate;
static float g_pit_t0; /* service start, for "Pit Timer" */
static char g_pit_timer_text[200]; /* the last "Pit Timer" text posted, for the journal's pitobj line */
static int g_pit_mask, g_pit_repair, g_pit_service, g_pit_stopgo;
/* The player's service the AI took over at its stall (Toggle AI Control during it, ai_switch; ai_player_serving): the
   pit object's service goes on as it began (its times, its description, the crew), the AI holding the car on its jacks
   and filling its tank (ai.c); its end is the pit object's (sub_563220, pit_ai_object: service_done without the full
   model). g_pit_kept_t0: the start of a service so ended, whose AI stop is not taken again as a new one. */
static int g_pit_kept;
static float g_pit_kept_t0 = -1.0f;
static int g_pit_repaired; /* the service's repair is on the car (service_repair: at its end, or when the AI took it) */
/* The car's AI approach flag (the AI object's 0x57A0, whoever drives: set by the lane's entry line outside the formation's
   phase, sub_4292C0 event 4; cleared by its exit line, event 5, the placements, sub_4304B0, and the AI's own stop at
   the stall, sub_429D50): what the AI that takes the car in the lane goes by (ai_player_take). */
static int g_pl_approach;
static int g_pit_arrived; /* the stall's arrival test passed, the service waits for the car to stand (sub_563750 state 3) */
/* The game's stop state 4 of a car placed in its garage (sub_47FA60), until it leaves the lane (sub_560490). */
static int g_garage4;
/* The pit object's mark "in the lane" (+2032, spec_stands 14.1): set by the lane's entry (sub_560290) and by the
   placement in the garage (sub_55E180), cleared by the lane's exit (sub_560490) and the placement on the grid
   (sub_55E1A0). Apart from the vehicle's own "in the pits" (g_in_pits): the lane's test of sub_563750 clears the mark
   alone. g_pit_wp, g_pit_wp_at: the vehicle's waypoint as sub_593F50 keeps it (searched again once the car's place has
   moved 0.25 m, or without one; a placement, sub_59C540, forgets it), and the place it was searched at. */
static int g_pit_mark, g_pit_wp = -1;
static float g_pit_wp_at[3];
/* The player's lane worker (spec_stands 8.4): side -1 none, 0 left, 1 right; state 0 hidden, 1 holding, 2 waving; the
   clock of his wave (s); his pose (turn as rows, place); the hint of the car's lane point. */
static struct {
    int side, state, hint;
    float clock, pos[3], rot[9];
} g_worker = {-1, 0, -1, 0, {0, 0, 0}, {0, 0, 0, 0, 0, 0, 0, 0, 0}};
/* The crew of the player's car as the stop's state moves it (sub_562B80, sub_562CA0; spec_stands 8.3, 11.1), whoever
   drives the car: shown and put on the stall at the states 1 and 2, hidden at 0, left as it is at 3 and 4; at the
   service's start put again on the car, at the same offset R (0, 0.4, 2.1) from the car's point R and on the car's turn
   (sub_595520, sub_55C170), until the next state that moves it. served: the crew stands on the car; car: its frame
   then (rows of the turn, the point R). crew_show: the change to the state 1 or 2 (sub_562E30 -> sub_562B80), at
   once, as a request and the lane's entry can come in the same step as the service's start. */
/* t_show, t_app (the port's animated crew, crew.h: its call and the lollipop man's guide as the simulation takes them,
   so that its minimum stop, crew_min_stop, and its steps read the same clock): the step of its call (crew_show), the
   step the car's point R came within 30 m of the stall's mark in the state 2 (-1 not yet). called: the animated crew's
   stop is on (from its call to the state 0, or to the start of the next session: crew_session_start); the game's crew
   follows shown alone. ended: how that stop ended (crew.h CREW_ENDED_HIDDEN, CREW_ENDED_SESSION), for its men still
   out (capture_crew). */
static struct {
    int shown, served, state, called, ended;
    float t0, car[12];
    float t_show, t_app;
    /* the stall's garage front for the animated crew (crew_front_fill), measured once a call: at the call front_at */
    float front[CREW_FRONT_N], front_at;
    int front_ok;
} g_crew = {0, 0, 0, 0, 0, -1.0f, {0}, -1.0f, -1.0f, {0}, -1.0f, 0};
static int g_crew_kinds_said; /* the cars whose kind for the animated crew the journal gave this race load, the player's first */

static void ai_crews_reset(int walk);

/* A change of the stop's state to 1 or 2 shows the game's crew and poses it again on the stall (sub_562E30 ->
   sub_562B80), whether it was shown or not. For the port's animated crew a change from any other state (0, 3 or 4,
   g_crew.state still the state before the change) is a new call: its clock starts again (t_show), its men come out
   for this stop; 1 then 2 (the request, then the lane's entry) is the same call. Until 23 November 2026 the port took a
   new call only for a crew hidden before: a crew a placement had left shown (the restart of a race during a stop, a
   stop left by Escape) kept the call of the stop before, and its men's steps and the wheels in their hands ran on that
   old clock (a wheel left off the car after the stop). The car handed to the AI during its service (ai_switch: the
   state 3, then 2, the AI's stop from now on) is the same call: its men, at the car, are not called out again from the
   garage (until 26 November 2026 they vanished there and came out again); the service they were doing is over for
   them (crew.c, "A stop that ends early"). */
static void crew_show(void) {
    if (!g_crew.shown || !g_crew.called || (g_crew.state != 1 && g_crew.state != 2 && !(g_crew.state == 3 && pl_ai()))) {
        g_crew.t_show = g_clock;
        g_crew.t_app = -1.0f;
    }
    g_crew.shown = 1;
    g_crew.called = 1;
    g_crew.served = 0;
    g_crew.ended = 0;
}

static int stop_state(void);

/* A placement writes the stop's state directly, without sub_562E30 (sub_47FA60: sub_55E180 the state 4 in its garage,
   sub_55E1A0 the state 0 on the grid): the crew stays as it was, shown or hidden, on the stall or on the car. Until
   22 November 2026 the port hid it at a placement on the grid (its state 0). */
static void crew_placed(void) {
    g_crew.state = stop_state();
    /* (a placement clears the car's AI approach flag, sub_4304B0) */
    g_pl_approach = 0;
}

/* The start of a session, a restarted race's included (Game::Restart, sub_463DD0 -> DynMan::Restart, sub_461680: each
   car placed in its garage by sub_480D90 -> sub_47FA60, its stop's state written 4 directly; the pit object is not made
   again in a single-player session, sub_481640 skipped). The game's crew keeps its rule (crew_placed: shown or hidden as
   it was). The port's animated crews (a port feature, crew.h) end their stops there: their men still out walk back to
   the garage (CrewView.ended CREW_ENDED_SESSION: capture_crew, capture_ai_crews; manual "Animated pit crew (a port
   feature)", "A stop that ends early"), the car's wheels whole (the placement repairs it), their next call the next
   change to the state 1 or 2 (crew_show). Until 23 November 2026 a race restarted during a stop kept the crew called:
   its men came out of the garage at the race's start and went back, and the next stop ran on the old call (a man moved
   with the car, a wheel left off); until 26 November 2026 the men out vanished there. */
static void crew_session_start(void) {
    g_crew.called = 0;
    g_crew.ended = CREW_ENDED_SESSION;
    g_crew.t0 = -1.0f;
    ai_crews_reset(1);
}

/* The jacks' calendar of the player's service (spec_ia_suspension 6): the tyre lines asked (bit l - PL_TIRES) and the
   end of the tyres' part of the service (their time and its random delay), s from its start. */
static int g_pit_tire_lines;
static float g_pit_tire_end, g_pit_lift[4];
static float g_pit_fuel_to;
static int g_ready_said;
static float g_lap_fuel = -1.0f, g_fuel_per_lap;

/* rand / 32767 (gamerand.h). */
static float frand(void) {
    return game_rand_u();
}

static int flag_rules(void) {
    return (int)settings_value("Flag Rules", 2);
}

/* Rules of the series (sub_484650, spec_seances 2): the track's GDB, then the current season's block of the rFm, its
   DefaultScoring, its root; the game's default without any. scoring3 leaves DefaultScoring out (sub_5BE880:
   NumStartingLights, PitOrderByQualifying). */
static float scoring(const char *key, float fallback) {
    float v = track_gdb_value(key, -1.0e30f);
    if (v > -1.0e29f) return v;
    return g_weekend.rfm ? rfm_rule(g_weekend.rfm, apps_season_name(), key, fallback, 0) : fallback;
}

static float scoring3(const char *key, float fallback) {
    float v = track_gdb_value(key, -1.0e30f);
    if (v > -1.0e29f) return v;
    return g_weekend.rfm ? rfm_rule(g_weekend.rfm, apps_season_name(), key, fallback, 1) : fallback;
}

/* Offsets of the car from a grid slot or pit box (forward is -z of the given yaw). */
typedef struct SlotOffset {
    float dist, along, across, dot;
    float dist3; /* the same in 3D (sub_469F00 as a landmark: the grid's alignment and the false start) */
} SlotOffset;

/* Measured from the car's AIW point (the front of the body on the CG axis), as rFactor does. */
static void slot_offset(const float pos[3], float yaw, SlotOffset *o) {
    float fx = -sim_sinf(yaw), fz = -sim_cosf(yaw), q[2], ref[3];
    float rx, ry, rz;
    phys_aiw_q(spin_front_z(0), q);
    ref[0] = g_pos[0] + q[0] * g_rot[0] + q[1] * g_rot[6];
    ref[1] = g_pos[2] + q[0] * g_rot[2] + q[1] * g_rot[8];
    ref[2] = g_pos[1] + q[0] * g_rot[1] + q[1] * g_rot[7];
    rx = ref[0] - pos[0];
    rz = ref[1] - pos[2];
    ry = ref[2] - pos[1];
    float cx = -g_rot[6], cz = -g_rot[8];
    float cl = sqrtf(cx * cx + cz * cz);
    o->dist = sqrtf(rx * rx + rz * rz);
    o->dist3 = sqrtf(rx * rx + ry * ry + rz * rz);
    o->along = rx * fx + rz * fz;
    o->across = fabsf(rx * fz - rz * fx);
    o->dot = cl > 1e-4f ? (cx * fx + cz * fz) / cl : 0;
}

static int grid_offset(SlotOffset *o) {
    float pos[3], yaw;
    if (!track_grid(g_weekend.grid_slot, pos, &yaw)) return 0;
    slot_offset(pos, yaw, o);
    return 1;
}

static int g_test_start = -1;

/* Emulator test only: force the start type (0 standing, 1 formation, 2 rolling, 4 fast rolling). */
void race_test_start(int mode) {
    g_test_start = mode;
}

void race_test_skip_formation(float after) {
    g_test_skip = after;
}

static int start_mode(void) {
    int m = g_test_start >= 0 ? g_test_start : (int)settings_value("Formation Lap", START_DEFAULT);
    if (m == START_DEFAULT) {
        int force = (int)settings_value("Force Formation", 0);
        /* The rules' four levels (GDB, season, DefaultScoring, root); without the key the game starts standing. */
        m = (int)scoring("FormationAndStart", -1.0f);
        if (m < 0 || m > START_ROLLING) m = START_STANDING;
        if (m == START_STANDING && (force & 1)) m = START_FORMATION;
        else if (m == START_FORMATION && (force & 2)) m = START_STANDING;
        else if (m == START_ROLLING && (force & 8)) m = START_FAST_ROLLING;
    }
    return m < 0 || m > START_FAST_ROLLING ? START_STANDING : m;
}

/* The start location of a race (sub_489470 as a landmark, spec_nombre_adversaires 6.5): the key of its start type,
   StandingStartLoc, FormationStandingStartloc or RollingStartLoc (a fast rolling start too), from the GDB, then the
   rFm, 0 without. Not 0, the field lines up on [ALTGRID] and the AI starts on that branch of the AIW (the pit lane). */
static int start_loc(void) {
    static const char *const keys[3] = {"StandingStartLoc", "FormationStandingStartloc", "RollingStartLoc"};
    int type = g_start_mode == START_FORMATION ? 1 : g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING ? 2 : 0;
    return (int)scoring(keys[type], 0);
}

/* NumStartingLights (the three levels without DefaultScoring), 5 without, 1 to 6 (spec_seances 10). */
static int lights_count(void) {
    int n = (int)scoring3("NumStartingLights", 5);
    return n < 1 ? 1 : n > 6 ? 6 : n;
}

static int g_walk_cam; /* the steward's +229 (below, with phase 2) */

/* The placings of a race's phases 3 and 4 (sub_464AE0 -> sub_47FA60, spec_controle_ia 13.4): every car's starter started
   at once, the engine under its idle at its idle (sub_595480 with 1 for the AI's type: ai_engines_start; the player's
   own car, sub_56BDD0 with 1: its ignition on, phys_engine_start). */
static void phase_engines(void) {
    ai_engines_start();
    if (g_driving && !pl_ai()) phys_engine_start(1);
}

static void start_lights(void) {
    /* The lights' phase (4) begins: the change of phase lowers the steward's +229 (sub_464AE0), its first frame gives
       the starting view back (phase2_view from start_update). */
    g_walk_cam = 0;
    /* The launch (sub_4844A0, in the frame at 24 bits): the first light the clock's double + 3 as a float, the green
       (that + 2r) + 5, r the shared table's next uniform. Until 27 November 2026 the port added the 5 before the 2r. */
    if (g_net_mode == 2 && g_nc_on && g_nc.lights_t0 >= 0) {
        /* A client: the server's launch (its class 3 subtype 10, applied by sub_484560 on every machine), on the common
           clock. */
        g_lights_t0 = g_nc.lights_t0;
        g_green_at = g_nc.green_at;
    } else {
        g_lights_t0 = CLK24(g_clock + 3.0f);
        g_green_at = (g_lights_t0 + 2.0f * frand()) + 5.0f;
    }
    phase_engines();
    /* Every car's lap now starts at the green, from timing sector 0 (spec_classement 3), the player's too. */
    ai_lights();
    g_cur_sector = 0;
}

/* ---------- The player's penalties, disqualifications and fines (spec_penalites 2) ----------
   A list of six entries at most, oldest first (sub_467600, sub_467980 as landmarks): type, laps left to serve it
   (LapsToServePenalty when it comes, 3 without the key) and seconds. With AdditivePenalties, or six entries already, a
   new one goes into the first entry instead. Nothing is given to a car whose finish status is not 0. The AI is never
   penalised automatically (spec_drapeaux 3.8). */
static int g_finish_status, g_dnf_why;
static float g_finish_t;
static int g_wheel_lost;
/* The clock when the player goes back to the monitor at once (-1 none): Vehicle Removal, the stop at the stall of a
   closed lane without No AI Control (the 5 s way back of a finished or disqualified player is race_auto_monitor's); the
   player's crossings after a timed race's end (spec_seances 3.4, 4.3). */
static float g_monitor_at = -1.0f;
static int g_after_end;

static const char *pen_name(int type) {
    return type == PEN_STOP_GO ? "Stop/Go" : type == PEN_DRIVE_THROUGH ? "Drive Thru" : type == PEN_LONGEST_LINE ? "Longest Line" : "Error";
}

static int pen_count(int type) {
    int k, n = 0;
    for (k = 0; k < g_pen_n; k++) n += g_pen[k].type == type;
    return n;
}

static void stopgo_line(void);

/* The results' Penalty stream: "<driver> <what>". */
static void pen_log(const char *what) {
    char name[48], team[8], cls[8], text[256];
    apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
    snprintf(text, sizeof(text), "%s %s", name, what);
    results_stream("Penalty", g_clock, text);
}

/* A penalty received (sub_467600): the laps it takes away, then a new entry or the first one changed. */
static void pen_receive(int type, int secs, int laps_off) {
    char text[160];
    g_lap -= laps_off;
    if (g_pen_n > 0 && ((int)scoring("AdditivePenalties", 0) != 0 || g_pen_n >= PEN_MAX)) {
        Penalty *f = &g_pen[0];
        int add = secs >= 10 ? secs : 10;
        if (type == PEN_STOP_GO) {
            if (f->type == PEN_STOP_GO) {
                f->secs += add;
            } else {
                f->type = PEN_STOP_GO;
                f->secs = secs;
            }
        } else if (f->type != PEN_STOP_GO) {
            f->secs += add;
        } else {
            f->type = type;
            f->secs = add;
        }
    } else {
        Penalty *p = &g_pen[g_pen_n++];
        p->type = type;
        p->laps = (int)scoring("LapsToServePenalty", 3);
        p->secs = secs;
    }
    snprintf(text, sizeof(text), "received %s penalty, %ds, %dlaps. Result: penalties=%d, 1st=%s,%ds", pen_name(type), secs, laps_off, g_pen_n,
             pen_name(g_pen[0].type), g_pen[0].secs);
    pen_log(text);
    stopgo_line();
}

/* A penalty given (sub_4673F0): "Stop/Go Penalty: <why>" (Drive-Thru, Longest Line), then received. */
static void give_penalty(const char *why, int type, int secs, int laps_off) {
    static const char *const pre[3] = {"Stop/Go Penalty:", "Drive-Thru Penalty:", "Longest Line Penalty:"};
    char text[128];
    if (g_finish_status != 0) return;
    /* The prefix and the reason through the dictionary (sub_4673F0; spec_langue 2.3). */
    snprintf(text, sizeof(text), "%s %s", type >= 0 && type <= 2 ? lang_tr(pre[type]) : "ERROR!", lang_tr(why));
    say(text);
    if (secs > 63) secs = 63; /* the event's six bits */
    pen_receive(type, secs, laps_off);
}

/* The first penalty of a type served (sub_467980): it leaves the list, the others move up. */
static void pen_serve(int type) {
    char text[128];
    int k, i;
    for (k = 0; k < g_pen_n && g_pen[k].type != type; k++) {
    }
    if (k < g_pen_n) {
        for (i = k; i < g_pen_n - 1; i++) g_pen[i] = g_pen[i + 1];
        g_pen_n--;
    }
    snprintf(text, sizeof(text), "served 1st %s penalty, result: penalties=%d, 1st=%s,%ds", pen_name(type), g_pen_n, pen_name(g_pen[0].type),
             g_pen[0].secs);
    pen_log(text);
    stopgo_line();
}

/* The seconds of the first penalty of a type (sub_4678E0), 0 without one. */
static int pen_first_secs(int type) {
    int k;
    for (k = 0; k < g_pen_n; k++)
        if (g_pen[k].type == type) return g_pen[k].secs;
    return 0;
}

/* "Warning: <why>" (sub_467320), for a car still racing. */
static void warn(const char *why) {
    char text[128];
    if (g_finish_status != 0) return;
    snprintf(text, sizeof(text), "%s %s", lang_tr("Warning:"), lang_tr(why)); /* sub_467320 */
    say(text);
}

/* The player's car done for the session: status 1 finished, 2 retired, 3 disqualified; text the message (0 none). */
static void car_done(int status, const char *text) {
    g_finish_status = status;
    g_finish_t = g_finish_status == 1 && race_session_is_race() && g_green ? g_clock - g_green_time : 0;
    /* The game keeps the first failure it saw (spec_commissaire 2.1): a wheel torn off is the accident, then the car's
       first failure (engine 1, suspension 4, brakes 5: spec_annexes_physique 2.5, 2.9, 7.5), then the dry tank; a plain
       retirement has none ("DNF"). */
    g_dnf_why = g_finish_status != 2 ? 0 : g_wheel_lost ? 6 : phys_dnf_reason() ? phys_dnf_reason() : phys_fuel() <= 0.001f ? 9 : 0;
    g_done = 1;
    /* The car's end is not the session's (spec_seances 3.4): g_over is the session's (time over, phase 8). */
    g_pit_state = PIT_NONE;
    if (text) say(text);
    /* ArcadeSupport 1 (sub_4BD950 -> sub_539AF0(0), spec_petits_systemes 1): at the player's finish the hardware plugins
       are switched off, with the command's messages. */
    if (g_finish_status == 1 && g_arcade == 1 && !g_rp_replay_mode) {
        g_hw_plugins = 0;
        hud_message_remove(lang_tr("Hardware Plugins Enabled"));
        say(lang_tr("Hardware Plugins Disabled"));
    }
    /* No AI Control 0 (PLR, spec_controle_ia 2.6, 10.5; sub_4BD950): at the finish the AI takes the car over at once and
       the trackside cameras show it. The game changes only the car's type there (sub_59F670, no reset of its AI): the
       placement's state 0 becomes the race's 6, a state the AI kept stays (ai_player_take without reset). */
    if (g_finish_status == 1 && settings_value("No AI Control", 1.0f) < 0.5f && g_driving && !pl_ai() && !g_rp_replay_mode &&
        ai_player_take(g_pit_state, g_pl_approach, 0, g_clock, 0)) {
        ai_player_lap(g_lap, -1.0f);
        enter_trackside();
    }
    if ((g_finish_status == 1 || g_finish_status == 3) && settings_value("No AI Control", 1.0f) < 0.5f && g_driving && !g_rp_replay_mode)
        g_mon_t0 = g_clock;
}

static void take_flag(const char *text) {
    car_done(strncmp(text, "Disq", 4) == 0 ? 3 : strncmp(text, "Retired", 7) == 0 ? 2 : 1, text);
}

/* The classification after the winner's flag (the HUD's module 18, posted when a car takes the flag in first place,
   sub_4BD950; sub_51A7F0, sub_51E0E0, sub_51BF50, sub_51B600, sub_51A9C0; spec_controle_ia 2.6). It lasts 60 s at
   most. If the leader still races at its start it first shows its title 2 s; then its rows are the cars with at least
   the leader's laps (taken once), and it holds 2 s on a page while the rows end a page of 6, are the whole field, or
   reach the player's row (that one only once, unless cars behind still race). It is over at its 60 s, or out of a hold
   once the leader has finished and the rows reach the player's place with the player finished, or with every car
   shown. Over, with No AI Control 0, the leader and the player finished: the player's car the AI's, the trackside
   cameras on the leader and the winner's banner (module 16) posted, which takes the channel; otherwise it ends. It runs
   as a module of the broadcast overlays (below): posted, and drawn off the screen as the game draws it. */
static int g_cls_on, g_cls_state, g_cls_laps, g_cls_count, g_cls_mark, g_cls_seen, g_cls_banner, ov_after = -1;
static float g_cls_t, g_cls_title, g_cls_page;

static void classif_start(void) {
    g_cls_on = 1;
    g_cls_state = 0;
    g_cls_t = 60.0f;
    g_cls_title = g_cls_page = 0;
    g_cls_laps = g_cls_count = g_cls_mark = 0;
}

static void classif_step(float dt) {
    RaceStanding st[race_field_n()];
    int n, i, me = -1, done;
    if (!g_cls_on || !race_session_is_race()) return;
    n = race_standings(st, race_field_n());
    if (n <= 0) return;
    for (i = 0; i < n; i++) {
        if (st[i].ai < 0) me = i + 1;
    }
    if (g_cls_state == 0) {
        g_cls_state = 2;
        if (st[0].status == 0) {
            g_cls_state = 1;
            g_cls_title = 2.0f;
        }
    } else if (g_cls_state == 1) {
        if (g_cls_title <= 0) g_cls_state = 2;
    } else {
        int hold;
        if (g_cls_laps == 0) g_cls_laps = st[0].laps;
        for (i = 0, g_cls_count = 0; i < n; i++) g_cls_count += st[i].laps >= g_cls_laps;
        hold = (g_cls_count > 0 && g_cls_count % 6 == 0) || g_cls_count == n;
        if (me > 0 && g_cls_count == me && me != n) {
            hold = 1;
            if (g_cls_mark) {
                int k = me + 1;
                while (k < n && st[k - 1].status != 0) k++;
                if (k >= n) hold = 0;
            }
            g_cls_mark = 1;
        }
        if (hold) g_cls_page = 2.0f;
        done = g_cls_t <= 0 || (g_cls_page <= 0 && (g_cls_count == n || (st[0].status == 1 && me > 0 && g_cls_count >= me && g_finish_status != 0)));
        if (done) {
            if (settings_value("No AI Control", 1.0f) >= 0.5f || st[0].status != 1 || g_finish_status == 0) {
                g_cls_on = 0;
                return;
            }
            /* The winner's banner follows (module 16, sub_51BF50). */
            if (!g_cls_banner) {
                g_cls_banner = 1;
                g_cls_on = 0;
                ov_after = 16;
            }
            if (g_driving && !pl_ai() && !g_rp_replay_mode && ai_player_take(g_pit_state, g_pl_approach, 0, g_clock, 0)) ai_player_lap(g_lap, -1.0f);
            enter_trackside();
            g_drive_watch = st[0].ai;
            return;
        }
    }
    if (g_cls_t > 0) g_cls_t -= dt;
    if (g_cls_title > 0) g_cls_title -= dt;
    if (g_cls_page > 0) g_cls_page -= dt;
}

/* ---------- The broadcast overlays (Broadcast Overlay; sub_519450, sub_519BD0, sub_51AA50, sub_517400, sub_517350) ----------
   The HUD's TV modules share one channel. Offline only three are ever posted: 12, the watched car against the car
   ahead or behind, at each of its laps n with n mod 5 = 1 (sub_4BB640); 18, the classification, at each lap n >= 2 of the
   car in first place with n mod 5 = 2, and at the winner's flag (sub_4BD950); 16, the winner's banner, at the end of a
   classification that hands the player's car to the AI (sub_51BF50). The others (0 "STARTING GRID", 1, 2) are posted by
   the cinematic scripts only (sub_55B030, sub_55BAF0: no installed content has them, INVENTAIRE 16), 6 and 7 ("JUMP START
   PENALTY") by nothing. A module is posted with Broadcast Overlay on, when it exists for the game mode (12, 16 and 18 in
   modes 2 to 5, Settings Type; none of them in a test day), out of a replay, and when the module on show is not of an
   equal or higher priority (16: 52, 18: 51, 12: 49), the same module starting again. It runs 0.5 s after its posting,
   then each frame until it ends, the next one 0.5 s later. In this version its texts are placed off the screen (sub_517590
   takes the 1024 x 768 positions for fractions of the target, sub_5E4330) and its background has no height (sub_517930,
   background 1): the game shows nothing of them, and neither does the port; what they do besides (the classification's
   end) is kept. Module 12 lasts 4 s, module 16 up to 20 s while the watched car is the winner. */
static int g_ov_cur = -1;
static float g_ov_wait, g_ov_t;
static int g_ov_laps[GAME_FIELD_MAX], g_ov_known;

static void ov_reset(void) {
    g_ov_cur = -1;
    g_ov_wait = 0;
    ov_after = -1;
    g_ov_known = 0;
}

static int ov_prio(int id) {
    return id == 0 ? 100 : id == 16 ? 52 : id == 18 ? 51 : id == 12 || id == 2 ? 49 : 50;
}

/* The modules the game makes for a mode (sub_517400): 1 in modes 1 to 5, 0, 12, 16, 18 in modes 2 to 5, 2 in 3 to 5. */
static int ov_exists(int id, int mode) {
    if (mode < 1 || mode > 5) return 0;
    if (id == 1) return 1;
    if (id == 2) return mode >= 3;
    return mode >= 2;
}

/* at_once: the cinematic scripts' posting, started in the same frame (sub_519450's third argument). Durations: 12 4 s,
   16 20 s at most, 1 4 s (its "next" starts it again), 2 10 s; 0 never ends by itself (only the channel's emptying,
   spec_mods_seuls 7). */
static void ov_post_ex(int id, int at_once) {
    int mode = (int)settings_value("Settings Type", 2);
    if (settings_value("Broadcast Overlay", 1) == 0 || !ov_exists(id, mode) || g_rp_replay_mode) return;
    if (g_ov_cur >= 0 && g_ov_cur != id && ov_prio(g_ov_cur) >= ov_prio(id)) return;
    g_ov_cur = id;
    g_ov_wait = at_once ? 0.0f : 0.5f;
    g_ov_t = id == 12 || id == 1 ? 4.0f : id == 16 ? 20.0f : id == 2 ? 10.0f : id == 0 ? 3.0e38f : 0;
    if (id == 18) classif_start();
}

static void ov_post(int id) {
    ov_post_ex(id, 0);
}

/* sub_519450(-1): the channel emptied at once (no wait set). */
static void ov_clear(void) {
    g_ov_cur = -1;
}

/* sub_516D70: the module on show moves to its next element: module 1 starts its 4 s again; the others' elements are
   their texts, off the screen. */
static void ov_next(void) {
    if (g_ov_cur == 1) g_ov_t = 4.0f;
}

int race_tv_band(void) {
    return g_active && g_ov_cur == 0 && g_ov_wait <= 0;
}

/* ---------- The kiosk's session (spec_petits_systemes 9) ----------
   Without the local player's car (race_set_no_player before the load); at its first frame (sub_5BCD10) the channel's
   module 1 asked for (sub_516D30(1): posted by the channel's frame), the black bars of the camera manager closing over
   3 s (sub_4338B0(3)) on the monitor's picture; at the way back, opening in 0.1 s (sub_437960). The bars: 0 open .. 1
   closed, moving at their rate on the frame's real time. */
static float g_mon_lb, g_mon_lb_to, g_mon_lb_rate;
static uint64_t g_mon_lb_us;

void race_set_no_player(int on) {
    g_no_player = on != 0;
    ai_set_no_player(on);
}

int race_no_player(void) {
    return g_no_player;
}

void race_kiosk_begin(void) {
    ov_post(1);
    g_mon_lb = 0;
    g_mon_lb_to = 1.0f;
    g_mon_lb_rate = 1.0f / 3.0f;
    g_mon_lb_us = 0;
}

void race_kiosk_end(void) {
    g_mon_lb_to = 0;
    g_mon_lb_rate = 1.0f / 0.1f;
}

/* The automatic return of No AI Control 0 (sub_4BCF20 -> sub_4BCE50 -> sub_5BCF50) in a session without the player's car:
   the game reads the finish of its "player's vehicle" pointer, which DynMan::Init (sub_4612F0) sets to the first slot of
   control type 0 and, finding none, to slot 0 (sub_45F6C0(0)): the first car drawn, whose slot is 0 there (H). With the
   TV channel empty (dword_AB9928 == -1). */
int race_kiosk_field_done(void) {
    int st;
    if (!g_active || !g_no_player || settings_value("No AI Control", 1) != 0 || g_ov_cur >= 0 || ai_count() <= 0) return 0;
    st = race_session_is_race() ? ai_finish_status(0) : ai_session_done(0);
    return st == 1 || st == 3;
}

float race_monitor_letterbox(void) {
    uint64_t now = thread_now_us();
    float dt = g_mon_lb_us && now > g_mon_lb_us ? (float)((double)(now - g_mon_lb_us) * 1e-6) : 0;
    g_mon_lb_us = now;
    if (g_mon_lb < g_mon_lb_to) {
        g_mon_lb += g_mon_lb_rate * dt;
        if (g_mon_lb > g_mon_lb_to) g_mon_lb = g_mon_lb_to;
    } else if (g_mon_lb > g_mon_lb_to) {
        g_mon_lb -= g_mon_lb_rate * dt;
        if (g_mon_lb < g_mon_lb_to) g_mon_lb = g_mon_lb_to;
    }
    return g_active ? g_mon_lb : 0;
}

/* ---------- The HUD's gaps between two cars (sub_4B8A60, sub_595B50; spec_classement 6) ----------
   Each car keeps the timing of its lap in progress and of the one before (the game keeps every lap, +15760): the clock
   its lap began and its two splits from the line. */
typedef struct GapRec {
    int lap;          /* the laps completed when that lap began, -1 none */
    float t0, s1, s2; /* its start (clock), sector 1 and 2 splits from it, 0 not yet */
} GapRec;
static GapRec g_gap_rec[GAME_FIELD_MAX][2];
static int g_gap_known;

static void gap_reset(void) {
    g_gap_known = 0;
}

/* A car's timing now: laps, lap start, splits; ai -1 the player. */
static void gap_timing(int ai, int *laps, float *t0, float *s1, float *s2, int *tsec) {
    AiScore sc;
    if (ai < 0) {
        player_score(&sc);
        *laps = g_lap;
        *t0 = g_lap_start;
        *s1 = g_split_now[1];
        *s2 = g_split_now[2];
    } else {
        AiDash ad;
        float now[2] = {0, 0}, prev = 0;
        ai_dash(ai, &ad);
        ai_score(ai, &sc);
        ai_lap_splits(ai, now, &prev);
        *laps = ad.laps;
        *t0 = ad.lap_start;
        *s1 = now[0];
        *s2 = now[1];
    }
    *tsec = sc.tsec;
}

/* Every frame of a race: the records of each car (its lap in progress, the one before when it completes it). */
static void gap_poll(void) {
    int n = race_field_n(), i;
    if (!race_session_is_race()) return;
    for (i = 0; i < n && i < GAME_FIELD_MAX; i++) {
        int ai = i - 1, laps, tsec;
        float t0, s1, s2;
        GapRec *r = g_gap_rec[i];
        if (ai >= 0 && !ai_present(ai)) continue;
        gap_timing(ai, &laps, &t0, &s1, &s2, &tsec);
        if (!g_gap_known) r[0].lap = r[1].lap = -1;
        if (r[0].lap != laps) {
            r[1] = r[0];
            r[0].lap = laps;
            r[0].s1 = r[0].s2 = 0;
        }
        r[0].t0 = t0 > 0 ? t0 : 0;
        if (tsec >= 1) r[0].s1 = s1;
        if (tsec >= 2) r[0].s2 = s2;
    }
    g_gap_known = 1;
}

static const GapRec *gap_rec(int ai, int lap) {
    int k = ai + 1, j;
    if (k < 0 || k >= GAME_FIELD_MAX || !g_gap_known) return 0;
    for (j = 0; j < 2; j++) {
        if (g_gap_rec[k][j].lap == lap) return &g_gap_rec[k][j];
    }
    return 0;
}

/* The reference time at a car's place (sub_595B50): the AIW's reference times of its waypoint and the next and previous
   ones, a lap off across the line by its timing sector, along the chord. */
static float gap_ref(int ai, int tsec) {
    AiTrackHere o;
    float pos[3];
    if (ai < 0) player_place(pos);
    else ai_point(ai, pos);
    return ai_track_here(pos, tsec, &o) ? o.ref_t : -1.0f;
}

/* The gap from car a (ahead) to car b (sub_4B8A60): a car on lap 0 whose lap is not open counts as lap -1. On the same
   lap, the difference of their reference times; with Realtime Splits off, the difference of their crossings of the
   timing point b last crossed on that lap (its line, sector 1 or 2), or of their race times once b has the flag on a
   lap a has no record of. One lap more for a, and b ahead of it on the track: the reference lap less the difference.
   Otherwise whole laps (one less when a is behind b on the track). 1 with *secs or *laps, 0 when the game has no gap. */
int race_hud_gap(int a, int b, float *secs, int *laps) {
    AiScore sa, sb;
    int la, lb, ta, tb, fb = 0;
    float ra, rb, total_a = 0, total_b = 0;
    RaceStanding st[race_field_n()];
    int n, i;
    *secs = 0;
    *laps = 0;
    if (!g_active || a == b) return 0;
    if (a < 0) player_score(&sa);
    else ai_score(a, &sa);
    if (b < 0) player_score(&sb);
    else ai_score(b, &sb);
    n = race_standings(st, race_field_n());
    la = lb = 0;
    for (i = 0; i < n; i++) {
        if (st[i].ai == a) {
            la = st[i].laps;
            total_a = st[i].finish_t;
        }
        if (st[i].ai == b) {
            lb = st[i].laps;
            fb = st[i].status;
            total_b = st[i].finish_t;
        }
    }
    if (la == 0 && sa.mark == 0) la = -1;
    if (lb == 0 && sb.mark == 0) lb = -1;
    ta = sa.tsec;
    tb = sb.tsec;
    ra = gap_ref(a, ta);
    rb = gap_ref(b, tb);
    if (la == lb || (la == lb + 1 && ra < rb)) {
        const GapRec *pa, *pb;
        *secs = la == lb ? ra - rb : ai_ref_lap() - rb + ra;
        if (settings_value("Realtime Splits", 1) != 0) return 1;
        pa = gap_rec(a, lb);
        pb = gap_rec(b, lb);
        if (lb >= 0 && pa && pb) {
            float xa = tb == 1 ? pa->s1 : tb == 2 ? pa->s2 : 0, xb = tb == 1 ? pb->s1 : tb == 2 ? pb->s2 : 0;
            if (pa->t0 > 0 && pb->t0 > 0 && (tb == 0 || (xa > 0 && xb > 0))) {
                *secs = pa->t0 + xa - pb->t0 - xb;
                return 1;
            }
            return 0;
        }
        if (fb == 1 && !pb) {
            *secs = total_a - total_b;
            return 1;
        }
        return 0;
    }
    if (la <= lb) return 0;
    *laps = ra < rb ? la - lb - 1 : la - lb;
    return 1;
}

/* The laps the cars complete (sub_4BB640 at each one), the session's races. */
static void ov_laps(void) {
    RaceStanding st[race_field_n()];
    int n, i, watched = g_follow_ai;
    if (!race_session_is_race()) return;
    n = race_standings(st, race_field_n());
    for (i = 0; i < n; i++) {
        int key = st[i].ai < 0 ? 0 : 1 + st[i].ai;
        if (key >= GAME_FIELD_MAX) continue;
        if (g_ov_known && st[i].laps > g_ov_laps[key]) {
            int laps = st[i].laps;
            if (st[i].ai == watched && laps % 5 == 1) ov_post(12);
            if (i == 0 && laps >= 2 && (laps + 3) % 5 == 0) ov_post(18);
        }
        g_ov_laps[key] = st[i].laps;
    }
    g_ov_known = 1;
}

static void ov_step(float dt) {
    if (g_ov_cur < 0) return;
    if (g_ov_wait > 0) {
        g_ov_wait -= dt;
        return;
    }
    if (g_ov_cur == 18) {
        classif_step(dt);
        if (!g_cls_on) {
            g_ov_cur = -1;
            g_ov_wait = 0.5f;
        }
        if (ov_after >= 0) {
            int id = ov_after;
            ov_after = -1;
            ov_post(id);
        }
        return;
    }
    g_ov_t -= dt;
    if (g_ov_cur == 16) {
        /* While the watched car is the winner (sub_51BD30: finished, first). */
        RaceStanding st[race_field_n()];
        int n = race_standings(st, race_field_n());
        if (n <= 0 || st[0].ai != g_follow_ai || st[0].status != 1) g_ov_t = -1.0f;
    }
    if (g_ov_t <= 0) {
        g_ov_cur = -1;
        g_ov_wait = 0.5f;
    }
}

/* The black bars of the way back to the monitor (No AI Control 0): 0 open .. 1 closed (10 % of the height each). */
float race_letterbox(void) {
    float f;
    if (!g_active || !g_driving || g_mon_t0 < 0) return 0;
    f = CLK24(g_clock - g_mon_t0) / 0.5f;
    return f < 0 ? 0 : f > 1.0f ? 1.0f : f;
}

/* 1 once, when the way back to the monitor is due (main.c then leaves the car, as Exit To Monitor). */
int race_auto_monitor(void) {
    if (!g_active || !g_driving || g_mon_t0 < 0 || g_clock < g_mon_t0 + 5.0f) return 0;
    g_mon_t0 = -1.0f;
    ai_note("aitoggle: No AI Control 0, back to the monitor 5 s after the finish");
    return 1;
}

/* "Disqualified: <why> (-D credits)" (sub_467D60): finish status 3, out of its caution queue. The career is debited at
   once (sub_46EE70): Money += round(-FineMoneyMult x 2 % of max(money ; 5000)); D is what it took, written by the game's
   separators (sub_5BD6C0). */
static void disqualify(const char *why) {
    char amount[24], text[160];
    int money = apps_career_money();
    if (g_finish_status == 3) return;
    apps_money_text(apps_career_debit(0.02f * (float)(money > 5000 ? money : 5000)), amount, sizeof(amount));
    /* "Disqualified:", the reason and "credits" through the dictionary (sub_467D60). */
    snprintf(text, sizeof(text), "%s %s (-%s %s)", lang_tr("Disqualified:"), lang_tr(why), amount, lang_tr("credits"));
    /* Status 3 given here: the translated text no longer tells it (take_flag reads the English prefix). */
    car_done(3, text);
    ai_player_queue_leave();
}

/* "Fined D Credits: <why>" (sub_467030, "%s %s %s %s": "Fined", D, "Credits:", the reason), for a car still racing: the
   career debited at once (sub_46EE70), D what it took; nothing without a debit; the session's fines add up D. */
static void fine(const char *why, float credits) {
    char amount[24], text[160];
    int d;
    if (g_finish_status != 0) return;
    d = apps_career_debit(credits);
    if (d <= 0) return;
    apps_money_text(d, amount, sizeof(amount));
    /* "Fined", "Credits:" and the reason through the dictionary (sub_467030). */
    snprintf(text, sizeof(text), "%s %s %s %s", lang_tr("Fined"), amount, lang_tr("Credits:"), lang_tr(why));
    say(text);
    g_fines += (float)d;
}

/* At 53 bits, as the game's world pass runs them (sub_4625A0's tree; spec_multicorps 23): the player's car's removal
   (sub_5A0DA0). Evaluated so on the PC (simeval.h, PORT_AI_FLOAT_EVAL), until simeval_end.h; the rest of this file
   as the game's frame, at Direct3D's 24 bits (in float). */
#include "simeval.h"
/* Vehicle Removal (PLR "Vehicle Removal", 30 s; sub_5A0DA0 as a landmark; spec_replacements 3) for the player's car, at
   each CrashRecovery check, whatever its bits. Measured while the car races (finish status 0) under 2 m/s: from a point
   it left by more than 1 + 0.08 VR m on its wheels (up axis 0.5 or more), the time it stays there, as long as No AI
   Control is 0, its engine is stopped or a wheel is gone, the green has been given, it is not in its pit service and not
   within 2 m of its garage. Past VR seconds the car is out (mechanical state 2, engine smoke out) when it stands within
   7 m of the road's edge or on a side whose collision width is not wider than the road. Near or not, the game sets the
   player's interface state 2 (dword_AB8AE0, "leave the track", spec_replacements 8.2): the player goes back to the
   monitor, retired in a race after the green, the car reloaded in its garage. With No AI Control (1 by default) none of
   this applies to the player. */
static void player_removal(void) {
    float vr = settings_value("Vehicle Removal", 30.0f), v = phys_speed(), cg[3], d[3], r2, susp;
    float t = g_crash.rm_t;
    int k, wing;
    g_crash.rm_t = 0;
    if (!g_driving || v * v > 4.0f || g_finish_status != 0) return;
    player_place(cg);
    for (k = 0; k < 3; k++) d[k] = cg[k] - g_crash.rm_ref[k];
    r2 = (1.0f + 0.08f * vr) * (1.0f + 0.08f * vr);
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > r2 && g_rot[4] >= 0.5f) {
        memcpy(g_crash.rm_ref, cg, sizeof(cg));
        return;
    }
    if (settings_value("No AI Control", 1) > 0.5f) return;
    if (phys_damage_state(&wing, &susp) == 0 && phys_rpm() > 0.1f) return;
    if (!g_green || g_pit_state == PIT_SERVICE) return;
    {
        float gpos[3], gyaw = 0, rp[3];
        int pit = g_spawn_pit >= 0 ? g_spawn_pit : 0, spot = g_spawn_pit >= 0 ? g_spawn_spot : 0;
        if (track_garage(pit, spot, gpos, &gyaw)) {
            phys_ref_point(spin_front_z(0), rp);
            for (k = 0; k < 3; k++) d[k] = rp[k] - gpos[k];
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 4.0f) return;
        }
        g_crash.rm_t = t + 0.125f;
        if (!(g_crash.rm_t > vr)) return;
        /* Near the track the car is out (mechanical state 2); near or not, the player's interface state goes to 2
           (dword_AB8AE0, "leave the track", spec_replacements 8.2): back to the monitor at the next frame, retired in
           a race after the green, the car reloaded in its garage (race_stop_drive). */
        if (ai_removal_near_track(cg)) phys_vehicle_removed();
        if (g_monitor_at < 0) g_monitor_at = g_clock;
        {
            float from[3];
            memcpy(from, g_pos, sizeof(from));
            ai_reloc_note(-1, "removal", from, g_pos, "Vehicle Removal: back to the monitor");
        }
        (void)gyaw;
    }
}
#include "simeval_end.h"

static void queue_judge(float dt, int m);
static void queue_green(void);

static void go_green(void) {
    SlotOffset o;
    /* The rolling start's green judges the player in its file first (sub_488900, phase 3: m = 1). */
    if (race_session_is_race() && (g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING) && g_driving) queue_green();
    g_green = 1;
    g_green_time = g_clock;
    g_lights_t0 = -1.0f;
    if (!race_session_is_race()) return;
    g_lap_start = g_clock;
    g_s1_seen = 0;
    sound_commentary("GreenFlag", 0, 0, 0);
    /* "Green Flag!" for a rolling start only (a standing start's green is the lights going out, spec_seances 3.2); the
       skip's prompt taken off (sub_488900, phase 3). */
    if (g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING) {
        hud_message_remove(lang_tr("Press SPACE To Skip Formation Lap"));
        say(lang_tr("Green Flag!"));
    }
    /* False start, judged at the green on standing starts (spec_penalites 4, sub_469F00): in its slot when stopped
       (0.5 m/s), within 2.5 m, at most 1.75 m ahead (no bound behind) and heading within acos 0.75; a car in the pit
       lane is always right. Otherwise a drive-through within 7.5 m, a 10 s stop/go within 15 m, else disqualified. */
    if ((g_start_mode == START_STANDING || g_start_mode == START_FORMATION) && g_driving && !g_in_pits && grid_offset(&o)) {
        int ok = phys_speed() <= 0.5f && o.dist3 <= 2.5f && o.along <= 1.75f && o.dot >= 0.75f;
        if (!ok && flag_rules() != 0) {
            if (o.dist3 <= 7.5f) give_penalty("False Start", PEN_DRIVE_THROUGH, 0, 0);
            else if (o.dist3 <= 15.0f) give_penalty("False Start", PEN_STOP_GO, 10, 0);
            else disqualify("False Start");
        }
    }
}

/* The grid's alignment in the formation (sub_469F00 with the message): "Not Lined Up Properly" (level 2) while the
   player is within 20 m of the slot and not in it (stopped under 1 m/s, within 2 m, at most 1.375 m ahead, heading
   within acos 0.85), taken off once in it. */
static int lined_up(int say_it) {
    SlotOffset o;
    int ok;
    if (g_in_pits) return 1;
    if (!grid_offset(&o)) return 0;
    ok = phys_speed() <= 1.0f && o.dist3 <= 2.0f && o.along <= 1.375f && o.dot >= 0.85f;
    if (say_it) {
        if (ok) hud_message_remove(lang_tr("Not Lined Up Properly"));
        else if (o.dist3 < 20.0f) hud_message(lang_tr("Not Lined Up Properly"), 2);
    }
    return ok;
}

/* The player back on their grid slot, stopped. */
static void player_to_slot(void) {
    float pos[3], yaw = 0, from[3];
    if (!track_grid(g_weekend.grid_slot, pos, &yaw)) return;
    memcpy(from, g_pos, sizeof(from));
    phys_place_aiw(pos, yaw, spin_front_z(0));
    phys_halt();
    crash_reset();
    /* Put back on its slot in the formation or the race, the engine starts at once (spec_freins_moteur 2.6). */
    phys_engine_start(1);
    refresh_pose();
    g_eye_valid = 0;
    ai_reloc_note(-1, "grid-slot", from, g_pos, 0);
}

/* The lights launch after a formation (sub_4844A0, then the phase 4's placing, sub_464AE0): every AI car not lined up
   goes onto its slot, the player's too (a player at the monitor is not put on a slot). */
static void form_lights(void) {
    {
        /* Test log: when the lights come and how the field stood then (the AI cars, the player's under the AI apart). */
        char line[200];
        int n = 0, mis = 0, moving = 0;
        ai_form_alignment(&n, &mis, &moving);
        snprintf(line, sizeof(line), "formation: the lights at t %.2f s, %.2f s into the formation, %d of %d AI cars not lined up (%d moving)%s",
                 g_clock, g_clock - g_formation_t0, mis, n, moving, g_space ? ", Space" : "");
        ai_note(line);
    }
    /* The player's car the AI drives is placed with the AI's cars (its copy, ai_form_teleport), the player's here. */
    ai_form_teleport();
    if (g_driving && pl_ai()) refresh_pose();
    else if (g_driving && !lined_up(0)) player_to_slot();
    g_still_since = -1.0f;
    start_lights();
}

/* The rolling start's skip at its clock (sub_4863B0): with a [TELEPORT] 0, the player's car the AI's for 3 s (the
   switch's clock t + 3, not Driver Hotswap Delay; a car the player drives with no switch waiting), then every car on its
   [TELEPORT] place at 0.75 Vf (ai_form_skip); a player's car not under the AI is placed here (not set on the ground). */
static void ai_switch(void);
static void skip_rolling(void) {
    float tp[3], ty, pp[3], py = 0;
    if (!track_teleport(0, tp, &ty) || (tp[0] == 0 && tp[1] == 0 && tp[2] == 0)) return;
    if (g_driving && !pl_ai() && g_ai_due < 0) {
        ai_switch();
        if (pl_ai()) g_ai_due = g_clock + 3.0f;
    }
    if (!ai_form_skip(0.75f * g_form_vf, 1 + ai_count(), g_clock, pp, &py)) return;
    if (g_driving && !pl_ai() && (pp[0] != 0 || pp[1] != 0 || pp[2] != 0)) {
        float ang[3] = {0, py, 0}, org[3], from[3];
        memcpy(from, g_pos, sizeof(from));
        phys_origin_for(spin_front_z(0), pp, ang, org);
        phys_recover(org, ang);
        phys_set_forward_speed(0.75f * g_form_vf);
        refresh_pose();
        g_eye_valid = 0;
        ai_reloc_note(-1, "skip-formation", from, g_pos, 0);
    }
    g_cur_sector = 2;
}

/* The formation's skip (spec_formation 3.8; sub_48B200 and sub_488900, phase 3): while no skip is due and neither the
   lights nor the green are set, the Space key (or, for the fast rolling start, 1.5 s into the formation) asks for it,
   otherwise "Press SPACE To Skip Formation Lap" is posted again (level 3). Before a standing start the lights launch at
   once; a rolling start shows "Skipping Formation Lap ..." for 3 s, then skips (skip_rolling). */
static void skip_step(void) {
    int rolling = g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING;
    if (g_green || !g_race_started || g_start_mode == START_STANDING || g_recon == 1 || g_recon == 2) return;
    if (g_test_skip >= 0 && g_driving && g_clock >= g_formation_t0 + g_test_skip) {
        g_test_skip = -1.0f;
        g_space = 1;
    }
    if (g_skip == 0 && g_lights_t0 < 0 && g_roll_green < 0) {
        if (g_space || (g_start_mode == START_FAST_ROLLING && g_clock > g_formation_t0 + 1.5f)) {
            hud_message_remove(lang_tr("Press SPACE To Skip Formation Lap"));
            hud_message_remove(lang_tr("Beginning Formation Lap"));
            if (!rolling) {
                form_lights();
            } else {
                g_skip = 1;
                g_skip_at = g_clock + 3.0f;
            }
        } else {
            hud_message(lang_tr("Press SPACE To Skip Formation Lap"), 3);
        }
    }
    if (g_skip == 1) {
        if (g_clock <= g_skip_at) {
            hud_message(lang_tr("Skipping Formation Lap ..."), 3);
        } else {
            hud_message_remove(lang_tr("Skipping Formation Lap ..."));
            g_skip = 2;
            skip_rolling();
        }
    }
}

/* The race's run-up to the green.
   Formation then standing start: from 20 s after the formation began, the lights launch once the whole
   field is lined up, or once at most a quarter of it is not and none of those moves for more than 10 s;
   every car not lined up, the player included, is then put on its slot.
   Rolling start: the green falls 1 s after the AI says the field is ready (leader gone, head of the files
   in the last quarter past the pole's rolling position + D, files settled). */
/* The reconnaissance laps' options (PLR): Recon Pit Open and Recon Pit Closed, seconds, 300 and 150, 30 to 900. */
static float recon_option(const char *key, float def) {
    float v = settings_value(key, def);
    return v < 30.0f ? 30.0f : v > 900.0f ? 900.0f : v;
}

/* "<prefix>mm:ss" of the reconnaissance timer (sub_483140): the time t + 1, the previous second's text taken off. */
static char g_recon_text[64];
static void recon_say(float t, const char *prefix) {
    char text[64];
    float v = t + 1.0f;
    int m = (int)(v / 60.0f), s = (int)(v - (float)m * 60.0f);
    snprintf(text, sizeof(text), "%s%02d:%02d", prefix, m, s);
    if (g_recon_text[0] && strcmp(text, g_recon_text) != 0) hud_message_remove(g_recon_text);
    str_copy(g_recon_text, sizeof(g_recon_text), text);
    hud_message(text, 3);
}

static void recon_clear(void) {
    if (g_recon_text[0]) hud_message_remove(g_recon_text);
    g_recon_text[0] = 0;
}

/* The reconnaissance laps (spec_formation 3.2; sub_489470 and sub_488900, phases 0 and 1): a race whose Reconnaissance
   (PLR, by mode, 0 to 12: only its being set counts) is set starts with the field in its garages and its pit exit red;
   at 30 s the exit opens (phase 1), and Recon Pit Open seconds later it is red again; Recon Pit Closed seconds after
   that the start procedure runs as without them (race_procedure_begin). With Recon Timer (1): "Time until pit closes:
   mm:ss" while the exit is open, then "mm:ss", the time left; the timer's text is taken off as the exit closes and at
   the end. No car is placed at the opening (the phase change places none in phase 1, sub_464AE0); the AI keeps its
   garage (its mode 0 holds it, sub_427E40 sets no other in phase 1 save for a car reset then, a car the AI is given). */
static void race_procedure_begin(void);
static void girls_remove(void);
static int walkthrough(void);
static void recon_step(void) {
    float shut, left;
    if (g_recon != 1 && g_recon != 2) return;
    if (g_recon == 1) {
        if (g_clock < g_recon_t0) return;
        g_recon = 2;
        ai_note("recon: the pit exit opens");
    }
    left = g_recon_end - g_clock;
    /* 15 s before the end, without the walkthrough, the hostesses go (sub_4888D0, spec_mods_seuls 8). */
    if (left < 15.0f && !walkthrough()) girls_remove();
    if (left <= 0) {
        recon_clear();
        g_recon = 3;
        ai_note("recon: over, the start procedure");
        race_procedure_begin();
        return;
    }
    shut = recon_option("Recon Pit Open", 300.0f) + g_recon_t0 - g_clock;
    if (settings_value("Recon Timer", 1.0f) < 0.5f) return;
    if (shut >= 0) {
        recon_say(shut, lang_tr("Time until pit closes: "));
    } else {
        if (shut > -0.5f) recon_clear();
        recon_say(left, "");
    }
}

/* ---------- The steward's phase 2: the pre-race presentation (spec_mods_seuls 5 to 8; sub_489470 state 7, sub_488900,
   sub_48B200, sub_484870) ----------
   A race with Grid Walkthrough (by game mode; QUICK 1 in the installed profile) goes through phase 2 before its
   formation or lights, script or not: the view on the track's cameras at its first frame; the track's .cin event
   PreRacePresentation started and played; its end when the script does not play and 4 s (formation, rolling) or 1.5 s
   (standing) have gone, or on Space once the script has played 1 s, or at 300 s; once the script does not play and 3 s
   (1.5 s) have gone, the script stopped and, the player in the car on the track's cameras, the starting view given back
   (sub_484870, once: the steward's +229, g_walk_cam). Every change of phase lowers that byte again (sub_464AE0 writes
   byte_9D4B55, the steward's +229) and the frames of the formation (phase 3) and of the lights (phase 4) call
   sub_484870 (sub_488900 cases 3 and 4): at their first frame the starting view comes back whatever phase 2 did. A
   standing start reaches phase 2's end first (1.5 s): the view comes back as the lights' phase begins, 3 s before the
   first light. Until 18 November 2026 the port missed that call and left a standing start on the track's cameras. The
   grid hostesses stand from the race's start (walkthrough or reconnaissance laps) until the formation or the lights. */
static char g_cin_gdb[PATH_CAP], g_cin_veh[PATH_CAP];
static int g_walk_on, g_walk_cam, g_girls_on;
static float g_walk_t0, g_walk_end, g_cin_dt;
static int g_cin_key[GAME_SLOTS], g_cin_place[GAME_SLOTS], g_cin_n; /* the cars (0 the player, 1 + AI), their places */
static void procedure_go(void);
/* Port tool ("prof cinema:"): phase 2's frames and their time (script and walk), the hostesses' placing. */
static uint64_t g_cin_us, g_cin_place_us;
static unsigned g_cin_frames;

void race_cinema_prof_line(char *out, size_t cap, int frames) {
    (void)frames;
    snprintf(out, cap, "prof cinema: %u frames of phase 2, %.3f ms each (script and walk), hostesses placed in %.2f ms, script state %d", g_cin_frames,
             g_cin_frames ? (double)g_cin_us / 1000.0 / (double)g_cin_frames : 0.0, (double)g_cin_place_us / 1000.0, cinema_state());
    g_cin_frames = 0;
    g_cin_us = 0;
}

static int walkthrough(void) {
    return race_session_is_race() && settings_value("Grid Walkthrough", 1.0f) != 0;
}

/* The cars in the game's vehicle order (the player's first here) and their places now. */
static void cin_cars(void) {
    RaceStanding st[race_field_n()];
    int n = race_standings(st, race_field_n()), i, a;
    g_cin_n = 0;
    g_cin_key[g_cin_n++] = 0;
    for (a = 0; a < ai_count() && g_cin_n < GAME_SLOTS; a++) {
        if (ai_present(a)) g_cin_key[g_cin_n++] = 1 + a;
    }
    for (i = 0; i < GAME_SLOTS; i++) g_cin_place[i] = 0;
    for (i = 0; i < n; i++) {
        int key = st[i].ai < 0 ? 0 : 1 + st[i].ai;
        if (key < GAME_SLOTS) g_cin_place[key] = i + 1;
    }
}

/* Camera handles: a track camera 1 + its index, a vehicle camera 0x1000 + CAM_*, an onboard 0x2000 + its index. */
#define CINH_VEH 0x1000
#define CINH_ONB 0x2000

static int cin_cam_find(const char *name) {
    static const char *const fixed[4] = {"COCKPIT", "TVCOCKPIT", "NOSECAM", "SWINGMAN"};
    static const int cams[4] = {CAM_COCKPIT, CAM_TV_COCKPIT, CAM_NOSE, CAM_SWINGMAN};
    int i;
    for (i = 0; i < 4; i++) {
        if (strcasecmp(name, fixed[i]) == 0) return CINH_VEH + cams[i];
    }
    for (i = 0; i < onboard_count(); i++) {
        const LocalCam *c = onboard_cam(i);
        if (c && strcasecmp(name, c->name) == 0) return CINH_ONB + i;
    }
    for (i = 0; i < g_tcam_count; i++) {
        if (strcasecmp(name, g_tcam[i].name) == 0) return 1 + i;
    }
    return 0;
}

static int cin_cam_player(void) {
    int v = (int)settings_value("Starting View", 1);
    return CINH_VEH + (v == 1 ? CAM_COCKPIT : v == 2 ? CAM_NOSE : v == 3 ? CAM_SWINGMAN : CAM_TV_COCKPIT);
}

static int cin_cam_current(void) {
    float e[3], l[2], f, c[2], lod;
    if (cinema_walk_view(e, l, &f, c, &lod)) return CINEMA_WALK_CAM;
    if (g_camera == CAM_TRACKSIDE && g_tcam_count > 0) return 1 + (g_tcam_cur >= 0 ? g_tcam_cur : 0);
    if (g_camera == CAM_ONBOARD) return CINH_ONB + g_onboard;
    return CINH_VEH + g_camera;
}

/* sub_439CC0: a vehicle camera takes the view; a track camera becomes the track set's current one, seen only when the
   view is on the track's cameras. */
static void cin_cam_select(int h) {
    if (h <= 0 || h == CINEMA_WALK_CAM) return;
    if (h <= g_tcam_count && h < CINH_VEH) {
        tcam_activate(h - 1);
    } else if (h >= CINH_ONB) {
        if (h - CINH_ONB < onboard_count()) {
            leave_spectator();
            g_onboard = h - CINH_ONB;
            g_lc_valid = 0;
            set_vehicle_view(CAM_ONBOARD);
        }
    } else if (h >= CINH_VEH && h - CINH_VEH <= CAM_SWINGMAN) {
        leave_spectator();
        g_lc_valid = 0;
        set_vehicle_view(h - CINH_VEH);
    }
}

static void cin_cam_hold(int on) {
    g_cam_held = on;
}

static void cin_trackside(void) {
    enter_trackside();
}

static int cin_n(void) {
    return g_cin_n;
}

static int cin_place(int i) {
    return i >= 0 && i < g_cin_n ? g_cin_place[g_cin_key[i]] : 0;
}

static int cin_id(int i) {
    return i >= 0 && i < g_cin_n ? g_cin_key[i] - 1 : -1;
}

static int cin_player(void) {
    return -1;
}

static int cin_watched(void) {
    return g_follow_ai;
}

static void cin_watch(int id) {
    if (g_driving) g_drive_watch = id;
    else g_watch = id;
}

static int cin_slot(int slot, float pos[3]) {
    float yaw;
    return track_grid(slot, pos, &yaw);
}

static void cin_log(const char *line) {
    glview_log(line);
}

static void cin_host(void) {
    static int done;
    CinemaHost h;
    if (done) return;
    done = 1;
    memset(&h, 0, sizeof(h));
    h.cam_find = cin_cam_find;
    h.cam_player = cin_cam_player;
    h.cam_current = cin_cam_current;
    h.cam_select = cin_cam_select;
    h.cam_hold = cin_cam_hold;
    h.cam_trackside = cin_trackside;
    h.cars = cin_n;
    h.car_place = cin_place;
    h.car_id = cin_id;
    h.car_player = cin_player;
    h.watched = cin_watched;
    h.watch = cin_watch;
    h.grid_slot = cin_slot;
    h.tv_post = ov_post_ex;
    h.tv_clear = ov_clear;
    h.tv_next = ov_next;
    h.rand = game_rand;
    h.note = cin_log;
    cinema_host(&h);
}

/* The hostesses taken away (sub_4888D0). */
static void girls_remove(void) {
    int k;
    if (!g_girls_on) return;
    for (k = 0; k < 4; k++) track_grid_girls_pose(k, 0, 0);
    g_girls_on = 0;
    ai_note("gridgirls: taken away");
}

/* sub_485650 (spec_mods_seuls 8): for each car of the field, the game's order, a model drawn by rand() % 3, its slot's
   pose moved R (0.25 nu2, 0, 0.25 nu1 - 1.25) and turned 0.1 nu3 (the effects' centred table), rand() & 1 for its
   animation (none is read); made when Pitcrew Detail reaches its level (0 for grid places 1, 4, 7... and the player's
   car, else 1): the model on the ground (its lowest point), drawn 1.02 m lower from Pitcrew Detail 2, its sign 0.2 m
   higher; the signs' shared WCNUMBER and WCFLAG maps those of the last car made. */
static void girls_place(void) {
    static float pose[4][GAME_SLOTS][12];
    int count[4] = {0, 0, 0, 0}, detail = settings_pitcrew_detail(), i, k, last = -1;
    char line[160];
    girls_remove();
    if (!track_grid_girls_ready()) return;
    cin_cars();
    for (i = 0; i < g_cin_n; i++) {
        int key = g_cin_key[i], model = game_rand() % 3, grid, level, made;
        float pos[3], yaw, n1, n2, n3, rows[9] = {0, 0, 0, 0, 1, 0, 0, 0, 0}, y, gy, nrm[3];
        if (key == 0) {
            grid = g_weekend.grid_slot + 1;
        } else {
            AiScore sc;
            memset(&sc, 0, sizeof(sc));
            ai_score(key - 1, &sc);
            grid = sc.grid;
        }
        level = (grid >= 1 && (grid - 1) % 3 == 0) || key == 0 ? 0 : 1;
        made = detail >= level;
        track_grid(grid - 1, pos, &yaw);
        n1 = particles_nu();
        n2 = particles_nu();
        for (k = 0; k < 3; k++) {
            float r0 = k == 0 ? sim_cosf(yaw) : k == 2 ? -sim_sinf(yaw) : 0, r2 = k == 0 ? sim_sinf(yaw) : k == 2 ? sim_cosf(yaw) : 0;
            pos[k] += 0.25f * n2 * r0 + (0.25f * n1 - 1.25f) * r2;
        }
        y = pos[1];
        if (made && track_height(pos[0], pos[2], pos[1] + 8.0f, &gy, nrm)) y = gy - track_grid_girl_low(model);
        n3 = particles_nu();
        yaw += 0.1f * n3;
        (void)game_rand();
        if (!made) continue;
        rows[0] = sim_cosf(yaw);
        rows[2] = -sim_sinf(yaw);
        rows[6] = sim_sinf(yaw);
        rows[8] = sim_cosf(yaw);
        if (detail >= 2) {
            float *p = pose[model][count[model]++];
            memcpy(p, rows, sizeof(rows));
            p[9] = pos[0];
            p[10] = y - 1.02f;
            p[11] = pos[2];
        }
        {
            float *p = pose[3][count[3]++];
            memcpy(p, rows, sizeof(rows));
            p[9] = pos[0];
            p[10] = y + 0.2f;
            p[11] = pos[2];
        }
        last = key;
    }
    for (k = 0; k < 4; k++) track_grid_girls_pose(k, (const float(*)[12])pose[k], count[k]);
    g_girls_on = 1;
    if (last >= 0) {
        /* The sign's maps: <Number>.BMP else WCNUMBER.BMP; <NATIONALITY>.BMP else WCFLAG.BMP. */
        char veh[PATH_CAP], num[16], nat[48], name[48], team[8], cls[8], nfile[32], ffile[64];
        const char *nums[2], *flags[2];
        if (last == 0) {
            str_copy(veh, sizeof(veh), g_cin_veh);
            str_copy(nat, sizeof(nat), settings_string("Nationality", ""));
        } else {
            if (!apps_ai_file(last - 1, veh, sizeof(veh))) veh[0] = 0;
            ai_driver(last - 1, name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
            apps_driver_nationality(name, nat, sizeof(nat));
        }
        num[0] = 0;
        if (veh[0]) pylon_number_of(veh, num, sizeof(num));
        snprintf(nfile, sizeof(nfile), "%s.BMP", num);
        str_copy(ffile, sizeof(ffile), cinema_nationality(nat));
        for (k = 0; ffile[k]; k++) {
            if (ffile[k] >= 'a' && ffile[k] <= 'z') ffile[k] = (char)(ffile[k] - 'a' + 'A');
        }
        if (strlen(ffile) < 27) strcat(ffile, ".BMP");
        nums[0] = nfile;
        nums[1] = "WCNUMBER.BMP";
        flags[0] = ffile;
        flags[1] = "WCFLAG.BMP";
        track_grid_sign_map(0, nums, 2);
        track_grid_sign_map(1, flags, 2);
        snprintf(line, sizeof(line), "gridgirls: %d + %d + %d hostesses, %d signs (Pitcrew Detail %d), signs %s / %s", count[0], count[1], count[2], count[3],
                 detail, nfile, ffile);
    } else {
        snprintf(line, sizeof(line), "gridgirls: none made (Pitcrew Detail %d)", detail);
    }
    glview_log(line);
}

/* sub_489470 state 7: the script stopped, the .cin read, PreRacePresentation chosen; the hostesses with the walkthrough
   or reconnaissance laps. */
static void phase2_session(void) {
    cin_host();
    g_walk_on = 0;
    g_walk_cam = 0;
    g_cam_held = 0;
    girls_remove();
    if (!race_session_is_race()) return;
    cin_cars();
    cinema_prepare(g_cin_gdb, "PreRacePresentation");
    if (g_recon || walkthrough()) {
        uint64_t t0 = prof_now();
        girls_place();
        g_cin_place_us = prof_now() - t0;
    }
}

/* sub_484870 (the steward's +229 down): the script stopped; the player in the car with the view on the track's cameras:
   the starting view (sub_43B6A0). */
static void phase2_view(void) {
    if (g_walk_cam) return;
    cinema_stop();
    if (g_driving && g_camera == CAM_TRACKSIDE) apply_starting_view();
    g_walk_cam = 1;
}

/* A frame of phase 2 (sub_488900 case 2, then sub_48B200 case 2). */
static void phase2_step(void) {
    float dt = g_cin_dt, t_end = g_start_mode == START_STANDING ? 1.5f : 4.0f, t_view = g_start_mode == START_STANDING ? 1.5f : 3.0f;
    int idle;
    uint64_t t0 = prof_now();
    g_cin_frames++;
    if (!g_walk_cam) {
        enter_trackside();
        g_walk_cam = 1;
    }
    cin_cars();
    if (cinema_state() == 2) cinema_start();
    cinema_step(dt);
    g_cin_us += prof_now() - t0;
    if (g_net_mode != 2 && g_clock >= g_walk_end) {
        ai_note("phase 2: 300 s");
        g_walk_on = 0;
        procedure_go();
        return;
    }
    idle = !cinema_playing();
    if (g_net_mode != 2 && ((g_space && cinema_clock() > 1.0f) || (idle && g_clock > g_walk_t0 + t_end))) {
        cinema_stop();
        g_walk_on = 0;
        ai_note(g_space ? "phase 2: Space" : "phase 2: over");
        procedure_go();
    } else if (idle && g_clock > g_walk_t0 + t_view) {
        g_walk_cam = 0;
        phase2_view();
    }
}

static void start_update(void) {
    SlotOffset o;
    recon_step();
    if (g_net_mode == 1) net_host_rule();
    if (g_net_mode == 2) net_follow();
    if (g_green || !g_race_started) return;
    if (g_walk_on) {
        phase2_step();
        return;
    }
    /* The formation's and the lights' frames (sub_488900 cases 3 and 4): sub_484870, the starting view given back once
       after each change of phase, the player in the car on the track's cameras. */
    phase2_view();
    if (g_driving && grid_offset(&o) && o.dist > 30.0f) g_left_slot = 1;
    if (g_start_mode == START_FORMATION && g_lights_t0 < 0 && g_skip != 1) {
        int n = 0, mis = 0, moving = 0, me;
        ai_form_alignment(&n, &mis, &moving);
        n++;
        /* A player at the monitor (out of the car before the green) does not hold the start, nor is put on a slot; from
           15 s into the formation the player is told when not lined up (spec_formation 3.6.5). */
        me = !g_driving || lined_up(CLK24(g_clock - g_formation_t0) >= 15.0f);
        if (!me) {
            mis++;
            if (phys_speed() > 1.0f) moving++;
        }
        if (CLK24(g_clock - g_formation_t0) < 20.0f || !(mis == 0 || (mis <= n / 4 && moving == 0))) {
            g_still_since = -1.0f;
        } else if (mis > 0 && g_still_since < 0) {
            g_still_since = g_clock;
        }
        /* (On a client the server launches the lights: net_follow.) */
        if (g_net_mode != 2 && CLK24(g_clock - g_formation_t0) >= 20.0f &&
            (mis == 0 || (g_still_since >= 0 && CLK24(g_clock - g_still_since) > 10.0f)))
            form_lights();
    }
    if (g_net_mode != 2 && (g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING) && g_roll_green < 0 && g_skip != 1 &&
        ai_rolling_ready(g_clock))
        g_roll_green = g_clock + 1.0f;
    /* The skip is the deciding machine's (sub_48B200): never a client's. */
    if (g_net_mode != 2) skip_step();
    if (g_roll_green >= 0 && g_clock >= g_roll_green) {
        g_roll_green = -1.0f;
        go_green();
        return;
    }
    if (g_lights_t0 >= 0 && g_clock >= g_green_at) go_green();
}

/* ---------- Steward: incidents, local yellows, the full-course caution, blue flags (spec_drapeaux) ----------
   Every 0.07 s each car still in the race weighs in afresh (spec_commissaire 1, sub_48A870 as a landmark), all
   speeds in m/s. Its speed along its waypoint is compared with a threshold: max(0.21 V, V - 60) on the track, V
   the line's profile speed there, weight 1 (in the race's first 20 s of green, at most 4 (t - t_green) - 10);
   half the pit limit in the lane, weight 0.3; -1 at the stall, weight 0.05. Under it, with r = v / max(1,
   threshold) in [0, 1] and b = 1 - r^2: 0.3 w b on the road, 0.1 w b more than 2 m off it, plus 0.1 b + 0.05 w
   (off the road 0.05 w) when the car is on its side or roof, its engine under 10 rad/s or a wheel gone; and
   the slow car shows a local yellow where it is. A car going backwards faster than 5 m/s adds
   SpinRoad/OvalSeverity x w (x 0.67 off the road). With Flag Rules 2 in a race, the sum over the field above
   "Safety Car Thresh" x SafetyCarRoad/OvalMult brings out the full-course caution, except on the leader's last
   lap and in a timed race's last 2 s. Nothing is carried from one look to the next. */
enum { YEL_NONE, YEL_PENDING, YEL_CLOSED, YEL_LEAD, YEL_OPEN, YEL_LAST, YEL_RESTART };
#define SEV_CARS GAME_FIELD_MAX /* AI cars, the player last */
static int g_yel, g_yel_close, g_yel_freeze, g_yel_double, g_yel_n, g_yel_lap0, g_yel_lap_state, g_yel_extended;
static int g_yel_leader_seen, g_extra_laps, g_yel_lead_laps;
static float g_sev[SEV_CARS], g_local_d[SEV_CARS], g_local_until[SEV_CARS];
static float g_sev_next, g_sev_sum;
static int g_test_yellow = -1; /* emulator: -1 normal, 0 none, 1 one forced 120 s after the green (no other), 2 natural cautions */
static int g_yel_forced;
static int g_yel_thrown; /* the multiplayer's /throwyellow n (n > 1, its laps) or /clearyellow (2): 0 none */
/* The player's steward at 40 Hz (stew_tick, below; spec_penalites 3): the pit lane's speed zone at the last pass, the
   player's caution status the AI reported (10 in the queue), the cut under way (laps, place, branch and reference time
   at its start, its time, its lowest cos(heading, velocity)) and the session's cuts, the metres driven the wrong way,
   the blue flag (shown, its car, its time on that car, one hysteresis bit per AI car), the lap that will not be timed. */
static int g_pit_zone, g_yinfo_status;
static int g_cut_on, g_cut_laps, g_cut_place, g_cut_branch, g_cuts;
static float g_cut_t0, g_cut_time, g_cut_min;
static float g_wrong;
static float g_blue_t;
static int g_blue_on, g_blue_car = -1;
static unsigned char g_blue_bits[(GAME_SLOTS + 7) / 8];
static int g_lap_spoiled;
static int g_ruletest, g_ruletest_step; /* the test word "ruletest" (race_test_rules) and its last step */
static int g_exit_green;                /* a race's pit exit light has turned green (pit_exit_open) */
static void exit_light_step(void);
static void time_remaining(void);
/* The player's caution rules (spec_drapeaux_joueur 1.2, the score record +0x110 to +0x134): the head's timer, the
   "too slow" timer, the reference and last gaps, the last reminder, the car followed and since when, the car last
   announced, the last passing judged, judged once in this queue, may be followed; the car followed when the green was
   given (kept while the port's files are gone, -9 none); the warnings shown at the last pass (for the log). */
static float g_q_head_t, g_q_slow_t, g_q_g0, g_q_prev, g_q_remind_t, g_q_follow_t, g_q_pass_t;
static int g_q_follow, g_q_said, g_q_judged, g_q_followable = 1, g_q_green_f = -9;
static float g_q_announce_t;
static unsigned g_q_warns, g_q_warns_prev;

void race_test_yellow(int mode) {
    g_test_yellow = mode;
}


static void steward_reset(void) {
    int k;
    g_yel = YEL_NONE;
    /* The steward's start of a session (sub_489470): the pit entry's lamps to state 1, the caution lamps off
       (spec_circuits 11.2). */
    track_pitin_lights(1);
    track_caution_lights(0);
    g_yel_close = g_yel_freeze = g_yel_double = g_yel_n = g_yel_lap0 = g_yel_lap_state = g_yel_extended = 0;
    g_yel_leader_seen = g_extra_laps = g_yel_lead_laps = 0;
    for (k = 0; k < SEV_CARS; k++) {
        g_sev[k] = 0;
        g_local_until[k] = -1.0f;
    }
    g_sev_next = g_sev_sum = 0;
    g_yel_forced = 0;
    g_wheel_lost = 0;
    g_dark_acc = g_dark_t = 0;
    g_dark_was = g_auto_lights = 0;
    /* The score record's reset (sub_46A390): the penalties, the cuts, the wrong way, the blue flag. */
    g_pen_n = 0;
    memset(g_pen, 0, sizeof(g_pen));
    g_fines = 0;
    g_pen_queued = 0;
    g_pit_zone = g_yinfo_status = 0;
    g_cut_on = g_cuts = 0;
    g_wrong = 0;
    g_blue_t = 0;
    g_blue_on = 0;
    g_blue_car = -1;
    memset(g_blue_bits, 0, sizeof(g_blue_bits));
    g_lap_spoiled = 0;
    g_pit_can_stop = g_pit_green = 1;
    g_pit_stopped = 0;
    g_ruletest_step = 0;
    g_exit_green = 0;
    /* The caution rules' fields (sub_46A390). */
    g_q_head_t = g_q_slow_t = g_q_g0 = g_q_prev = 0;
    g_q_judged = 0;
    g_q_followable = 1;
    ai_player_followable(1);
    g_q_follow = 0x7fffffff;
    g_q_remind_t = g_q_follow_t = g_q_pass_t = -1.0e30f;
    g_q_said = -2;
    g_q_green_f = -9;
    g_q_announce_t = 0;
    g_q_warns = g_q_warns_prev = 0;
}

/* The player takes status 10 (sub_468350): the same fields, the last car announced -99. */
static void queue_enter(void) {
    g_q_head_t = g_q_slow_t = g_q_g0 = g_q_prev = 0;
    g_q_judged = 0;
    g_q_followable = 1;
    ai_player_followable(1);
    g_q_follow = 0x7fffffff;
    g_q_remind_t = g_q_follow_t = g_q_pass_t = -1.0e30f;
    g_q_said = -99;
}

/* Race length in laps with the laps the cautions added (0 for a timed race). */
static int laps_total(void) {
    const Session *s = session();
    return s->laps > 0 ? s->laps + g_extra_laps : 0;
}

/* The pit lane is closed to the player with ClosePits, while the caution is pending and in its state 2 (the AI asks for
   no stop in state 2 either way). */
static int pits_closed_now(void) {
    return g_yel_close && (g_yel == YEL_PENDING || g_yel == YEL_CLOSED);
}

static int leader_laps(void) {
    RaceStanding st[race_field_n()];
    return race_standings(st, race_field_n()) > 0 ? st[0].laps : 0;
}

/* One car's weight at this look; *slow is set when it is under its threshold (a local yellow where it is). */
static float incident_weight(const AiIncident *o, float since, int race, float vp, float spin, int *slow) {
    float th, w, c = 0;
    *slow = 0;
    if (o->where == 0) {
        th = -1.0f;
        w = 0.05f;
    } else if (o->where == 2) {
        th = 0.5f * vp;
        w = 0.3f;
    } else {
        th = sim_fmaxf(0.21f * o->v_wp, o->v_wp - 60.0f);
        w = 1.0f;
    }
    if (race && since < 20.0f) th = sim_fminf(th, 4.0f * since - 10.0f);
    if (o->v_along < th) {
        float r = o->v_along / sim_fmaxf(1.0f, th), b;
        if (r < 0) r = 0;
        if (r > 1.0f) r = 1.0f;
        b = 1.0f - r * r;
        *slow = 1;
        if (o->off_road) c = 0.1f * w * b + (o->crippled ? 0.05f * w : 0);
        else c = 0.3f * w * b + (o->crippled ? 0.1f * b + 0.05f * w : 0);
    }
    if (o->back_v > 5.0f) c += spin * w * (o->off_road ? 0.67f : 1.0f);
    return c;
}

static void caution_start(void) {
    int k;
    const char *ev;
    g_yel_close = scoring("ClosePits", 0) > 0;
    g_yel_freeze = scoring("FreezeOrder", 0) > 0;
    g_yel = YEL_PENDING;
    g_yel_n = 0;
    g_yel_double = 0;
    g_yel_leader_seen = 0;
    g_yel_lead_laps = leader_laps();
    for (k = 0; k < SEV_CARS; k++) g_sev[k] = 0;
    /* The caution's messages (sub_488180, spec_drapeaux_joueur 3.11). */
    say(lang_tr(g_yel_freeze ? (g_yel_close ? "Full-Course Yellow Pending (Track Order Frozen): Pits Closed" : "Full-Course Yellow Pending (Track Order Frozen)")
                             : (g_yel_close ? "Full-Course Yellow Pending: Pits Closed" : "Full-Course Yellow Pending")));
    ev = g_yel_freeze ? (g_yel_close ? "PendingFrozenClosed" : "PendingFrozen") : (g_yel_close ? "PendingClosed" : "Pending");
    sound_commentary(ev, 0, 0, 0);
}

static void incidents(int race, int oval) {
    const Session *s = session();
    float since = g_clock - g_green_time, vp = race_pit_vp(), lim, spin, sum = 0, afo;
    int i, n = ai_count(), fcy;
    /* Every 0.07 s of session clock, as the game's |t - last| >= 0.07. */
    if (g_clock < g_sev_next) return;
    g_sev_next = g_clock + 0.07f;
    lim = settings_value("Safety Car Thresh", 1.0f) * scoring(oval ? "SafetyCarOvalMult" : "SafetyCarRoadMult", 1.0f);
    afo = settings_value("Adjust Frozen Order", 1.0f);
    if (afo > 2.0f) afo = 2.0f;
    spin = scoring(oval ? "SpinOvalSeverity" : "SpinRoadSeverity", 0);
    fcy = race && flag_rules() >= 2 && g_test_yellow != 0 && g_yel == YEL_NONE && !ai_checkered() && !g_checkered;
    /* Not on the leader's last lap, nor in a timed race's last 2 s. */
    if (s->laps > 0 && leader_laps() >= laps_total() - 1) fcy = 0;
    if (s->seconds > 0 && g_clock >= g_green_time + s->seconds - 2.0f) fcy = 0;
    if (n > SEV_CARS - 1) n = SEV_CARS - 1;
    for (i = 0; i <= n; i++) {
        AiIncident o;
        int k = i < n ? i : SEV_CARS - 1, slow;
        g_sev[k] = 0;
        if (i < n) {
            ai_incident(i, &o);
        } else {
            float pos[3], rot[9], vel[3];
            if (!g_driving || g_done) continue;
            float x[3];
            phys_body(pos, rot, vel);
            place_of(pos, rot, x);
            ai_incident_at(x, rot, vel, &o);
            if (g_in_pits) o.where = 2;
            if (g_pit_state == PIT_SERVICE) o.where = 0;
            o.crippled = o.crippled || phys_rpm() < 95.49297f || phys_engine_dead() || g_wheel_lost;
            o.retired = race && g_finish_status == 2;
        }
        if (o.retired) continue;
        g_sev[k] = incident_weight(&o, since, race, vp, spin, &slow);
        sum += g_sev[k];
        /* Adjust Frozen Order (PLR, 1.0, 0 to 2; spec_drapeaux_joueur 3.14): a car out of the queue weighing more than
           A x the threshold moves down the frozen order past each car that passed it. */
        if (race && afo > 0 && g_sev[k] > afo * lim) ai_frozen_adjust(i < n ? i : -1);
        if (slow && o.where == 1) {
            g_local_d[k] = o.lap_dist;
            g_local_until[k] = g_clock + 2.0f;
        }
    }
    g_sev_sum = sum;
    if (fcy && g_test_yellow != 1 && sum > lim) {
        caution_start();
    } else if (fcy && g_test_yellow == 1 && !g_yel_forced && since >= 120.0f) {
        g_yel_forced = 1;
        caution_start();
    }
}

/* Lucky dog (LuckyDog, or "Lucky Dog Override"; bit 1 ovals, bit 2 road courses), with at least LuckyDogLapsLeft
   laps to go: the first car one lap down is let past the safety car at the last caution lap. */
static void lucky_dog(int oval) {
    RaceStanding st[race_field_n()];
    int rule = (int)settings_value("Lucky Dog Override", -1.0f), n, k, left;
    if (rule < 0) rule = (int)scoring("LuckyDog", 0);
    if (!(rule & (oval ? 1 : 2))) return;
    n = race_standings(st, race_field_n());
    if (n < 2) return;
    left = laps_total() > 0 ? laps_total() - st[0].laps : 1000;
    if (left < (int)scoring("LuckyDogLapsLeft", 10)) return;
    for (k = 1; k < n; k++) {
        char text[160];
        if (st[k].laps != st[0].laps - 1) continue;
        if (st[k].ai >= 0) ai_lucky_dog(st[k].ai);
        /* The game's line for any car (sub_486C10): on screen, in the results' stream as a score line; the commentary
           for the player's car only. "Lucky dog" and "has free pass to lap the field" through the dictionary, each on its
           own, around the name between quotes. */
        snprintf(text, sizeof(text), "%s \"%s\" %s", lang_tr("Lucky dog"), st[k].name, lang_tr("has free pass to lap the field"));
        say(text);
        results_stream("Score", g_clock, text);
        if (st[k].ai < 0) sound_commentary("PlayerLuckyDog", 0, 0, 0);
        return;
    }
}

/* The laps a caution adds at a crossing of the leader in the queue (sub_46A5C0, spec_seances 4.4), its laps after the
   crossing given; returns them. FinishUnderCaution (none without the key): with the leader 3 to 1 laps short of the end,
   for a value of 3 or more, or 1 and 2 before a restart's green, the laps short + 2 (odd values) or + 3 (even), when
   positive. CountCautionLaps present and 0 only: one lap when FinishUnderCaution added none. Both only for a race with a
   lap count; the AI's strategy hears of them. The lines go to the results' Score stream, not the screen. */
static int caution_laps(int laps) {
    int limit = laps_total(), add = 0, fuc = (int)scoring("FinishUnderCaution", 0);
    char text[128];
    if (limit <= 0) return 0;
    if (laps >= limit - 3 && laps <= limit - 1 && (fuc >= 3 || (fuc >= 1 && g_yel_extended != 2))) {
        add = laps - limit + ((fuc & 1) ? 2 : 3);
        if (add > 0) {
            g_yel_extended = 1;
            snprintf(text, sizeof(text), "Adding %d lap(s) to avoid finishing under caution (FinishUnderCaution=%d)", add, fuc);
            results_stream("Score", g_clock, text);
        } else {
            add = 0;
        }
    }
    if (scoring("CountCautionLaps", -1.0f) == 0 && add == 0) {
        add = 1;
        results_stream("Score", g_clock, "Incrementing MaxLaps because CountCautionLaps=0");
    }
    if (add > 0) {
        g_extra_laps += add;
        ai_add_laps(add);
    }
    return add;
}

/* The pits' reference of the cycle (sub_482FD0 as a landmark): the safety car is passing X - 100 m (X = 0, the timing
   line: spec_ai_physics 9) with at least a caution laps behind it, one more when it started that state within the
   window before the reference. */
static int sc_ready(const AiYellowInfo *yi, int a) {
    return yi->sc_at_ref && yi->sc_laps >= a + yi->sc_ref_extra;
}

/* The caution cycle (sub_48A3B0 as a landmark, spec_safetycar 3.5.4): 1 -> 2 when the leader has taken the yellow at
   the line (N = MinimumYellowLaps + a draw up to RandomYellowLaps); 2 -> 3 or 4 when the safety car passes the pits'
   reference with PitsClosedLaps - 1 caution laps (4 directly if N <= LeadYellowLaps, if N reaches the end, or if the next
   reference would already do), 3 -> 4 at the next one; 4 -> 5 once the safety car has crossed the line N - 1 times;
   5 -> 6 at the green test; 6 -> 0 once the safety car is in and the car that led the queue crossed. State 2 comes
   whatever ClosePits: the pits are closed to the player only with it, the AI asks for no stop in it either way. Before
   12 November (afternoon) the cycle ran on the leader's crossings of the AIW's start and went 1 -> 4 without ClosePits. */
static void caution_cycle(const AiYellowInfo *yi, int oval) {
    int guard;
    if (g_yel == YEL_NONE) return;
    /* The flag under the caution ends it; the field takes it at the line. */
    if (ai_checkered() || g_checkered) {
        g_yel = YEL_NONE;
        return;
    }
    /* The leader's crossings in the queue (an AI car's; the player's own is in finish_lap): the laps the caution adds. */
    {
        int real = leader_laps();
        if (real > g_yel_lead_laps) {
            g_yel_lead_laps = real;
            if (g_yel <= YEL_LAST && yi->leader_in) caution_laps(real);
        }
    }
    for (guard = 0; guard < 6; guard++) {
        int before = g_yel;
        switch (g_yel) {
        case YEL_PENDING:
            if (yi->leader_in) {
                int mn = (int)scoring("MinimumYellowLaps", 2), rnd = (int)scoring("RandomYellowLaps", 1);
                int pcl = (int)scoring("PitsClosedLaps", 1);
                g_yel_n = mn + (rnd > 0 ? game_rand() % (rnd + 1) : 0);
                if (g_yel_n < 1) g_yel_n = 1;
                /* A caution thrown by the multiplayer's administrator with its laps (/throwyellow n, sub_48A810). */
                if (g_yel_thrown > 1) g_yel_n = g_yel_thrown;
                g_yel_thrown = 0;
                g_yel_lap0 = pcl - 1 < 0 ? 0 : pcl - 1;
                g_yel = YEL_CLOSED;
                say(lang_tr(g_yel_close ? "Full-Course Yellow: Pits Closed" : "Full-Course Yellow"));
                sound_commentary(g_yel_close ? "CautionClosed" : "Caution", 0, 0, 0);
            }
            break;
        case YEL_CLOSED:
            if (sc_ready(yi, g_yel_lap0)) {
                int direct = g_yel_n <= (int)scoring("LeadYellowLaps", 2) || (laps_total() > 0 && g_yel_n + leader_laps() >= laps_total()) ||
                             sc_ready(yi, g_yel_lap0 + 1);
                g_yel = direct ? YEL_OPEN : YEL_LEAD;
                if (g_yel_close) {
                    say(lang_tr(direct ? "Pits Open" : "Pits Open To Lead Lap Vehicles"));
                    sound_commentary(direct ? "PitsOpen" : "PitsOpenLead", 0, 0, 0);
                }
            }
            break;
        case YEL_LEAD:
            if (sc_ready(yi, g_yel_lap0 + 1)) {
                g_yel = YEL_OPEN;
                if (g_yel_close) {
                    say(lang_tr("Pits Open"));
                    sound_commentary("PitsOpen", 0, 0, 0);
                }
            }
            break;
        case YEL_OPEN:
            if (yi->sc_laps >= g_yel_n - 1) {
                /* Last caution lap: double file when DoubleFileRestarts (or "Double File Override") allows it with
                   at least that many laps left. */
                int dfr = (int)settings_value("Double File Override", -1.0f), left;
                if (dfr < 0) dfr = (int)scoring("DoubleFileRestarts", 0);
                left = laps_total() > 0 ? laps_total() - leader_laps() : 1000;
                g_yel_double = dfr > 0 && left >= dfr;
                g_yel = YEL_LAST;
                /* Not when a car has already reached the race's laps - 1. */
                if (!(laps_total() > 0 && leader_laps() >= laps_total() - 1))
                    say(lang_tr(g_yel_double ? "Full-Course Yellow: Green Flag Next Time Around (Double File Restart)" : "Full-Course Yellow: Green Flag Next Time Around"));
                sound_commentary(g_yel_double ? "CautionEndDouble" : "CautionEnd", 0, 0, 0);
                lucky_dog(oval);
            }
            break;
        case YEL_LAST:
            if (yi->ready) {
                /* The restart judges the player in its queue while the state is still 5 (sub_488180, m = 1). */
                if (g_driving && g_yinfo_status == 10) queue_green();
                g_yel = YEL_RESTART;
                /* FinishUnderCaution 1 and 2 add laps no more once the restart's green is given. */
                g_yel_extended = 2;
                hud_message_remove(lang_tr("Cannot Wave Green Yet"));
                say(lang_tr("Green Flag!"));
                sound_commentary("GreenFlag", 0, 0, 0);
            }
            break;
        case YEL_RESTART:
            if (yi->restart_crossed && !yi->sc_on) {
                g_yel = YEL_NONE;
                /* The green (sub_488180, state 0): every longest line penalty left is purged. */
                while (pen_count(PEN_LONGEST_LINE) > 0) pen_serve(PEN_LONGEST_LINE);
            }
            break;
        }
        if (g_yel == before) break;
        /* The green is shown at least until the AI has taken it (its reply comes with the next frame). */
        if (g_yel == YEL_RESTART) break;
        /* A new state is reported to the AI before the next test on the same reference. */
        if (g_yel == YEL_LEAD) break;
    }
}

/* ---- the headlights (spec_phares 2, 4) ----
   The Headlights command (sub_5A6500): the car's switch turned over and the steward's two warnings taken off. The
   steward's night check (sub_46B7D0), at 40 Hz with dt 0.025 s, the player's car in full physics only: under a sun of
   brightness 0.5 on a HeadlightsRequired track, the headlights off, the car away from its place (garage, or its grid slot
   before a race's green): the game's automatic driving (Autopit in the lane: throttle and brake not the player's) lights
   them itself; else 15 s of warnings counted over the session (2 s given back at each new warning), then the
   disqualification "Driving In Dark Without Headlights". The warnings need a binding of Headlights (the key's name is in
   the text); the disqualification comes without. The steward's state: g_dark_* (with g_headlights). */
int race_headlights_shown(void) {
    return g_headlights || g_auto_lights;
}

static void headlights_command(void) {
    g_headlights = !g_headlights;
    hud_message_remove(lang_tr("Headlights Are Now Required"));
    hud_message_remove_containing(lang_tr("Turn On Headlights:"));
}

/* At 53 bits, as the game's world pass runs them (sub_4625A0's tree; spec_multicorps 23): the steward's tick of 40
   Hz (sub_46B7D0: the lane's speeding, the cuts, the queues and the yellows). Evaluated so on the PC (simeval.h,
   PORT_AI_FLOAT_EVAL), until simeval_end.h; the rest of this file as the game's frame, at Direct3D's 24 bits (in
   float). */
#include "simeval.h"
/* Within 2 m of its place (sub_595840, the car's AIW point, phys_aiw_q, against the place's): its garage, or its grid
   slot before a race's green (M: the game's flag that picks the grid). */
static int player_at_place(void) {
    float pos[3], yaw = 0, q[2], ref[3], dx, dy, dz;
    int have = race_session_is_race() && !g_green ? track_grid(g_weekend.grid_slot, pos, &yaw)
                                                  : track_garage(g_spawn_pit >= 0 ? g_spawn_pit : 0, g_spawn_spot >= 0 ? g_spawn_spot : 0, pos, &yaw);
    if (!have) return 0;
    phys_aiw_q(spin_front_z(0), q);
    ref[0] = g_pos[0] + g_rot[0] * q[0] + g_rot[6] * q[1];
    ref[1] = g_pos[1] + g_rot[1] * q[0] + g_rot[7] * q[1];
    ref[2] = g_pos[2] + g_rot[2] * q[0] + g_rot[8] * q[1];
    dx = ref[0] - pos[0];
    dy = ref[1] - pos[1];
    dz = ref[2] - pos[2];
    return dx * dx + dy * dy + dz * dz < 4.0f;
}

/* The steward's night check in log.txt ("lights:" lines, written with the relocations' journal, race_simlog_take):
   each warning that starts, the automatic headlights and the disqualification. */
static char g_light_notes[1024];
static int g_light_notes_len;

static void light_note(const char *text) {
    int n = snprintf(g_light_notes + g_light_notes_len, sizeof(g_light_notes) - (size_t)g_light_notes_len, "lights: %s (t %.2f s, warned %.2f s)\n",
                     text, g_clock, g_dark_t);
    if (n > 0 && g_light_notes_len + n < (int)sizeof(g_light_notes)) g_light_notes_len += n;
}

/* lat: the car's lateral offset from its waypoint (wp_perp, positive on the right), road_l / road_r that point's road. */
static void dark_tick(float dt, float lat, float road_l, float road_r) {
    int warn = 0, was_auto = g_auto_lights;
    float r = phys_feeler_reach() + 0.1f, c[3];
    g_auto_lights = 0;
    /* Laterally on the road of its waypoint, the reach of its feelers + 0.1 m included (spec_phares 4 point 4). */
    if (g_driving && !g_rp_replay_mode && !g_rp_instant && track_brightness() < 0.5f && !g_headlights && track_headlights_required() &&
        lat < road_r + r && lat > -(road_l + r) && !player_at_place()) {
        /* A car without either headlight instance (HLIGHTDS, HLIGHTPS) shows its headlights by itself, no warning. */
        if (!spin_instance_center("HLIGHTDS", c) && !spin_instance_center("HLIGHTPS", c)) {
            g_auto_lights = 1;
            if (!was_auto) light_note("night, a car without headlight instances: headlights shown by the steward");
        } else if (g_finish_status != 3) {
            g_dark_t += dt;
            if (g_dark_t <= 15.0f) {
                if (!g_dark_was) {
                    g_dark_t -= 2.0f;
                    if (g_dark_t < 0.0f) g_dark_t = 0.0f;
                    light_note(controls_assigned(CTL_HEADLIGHTS) ? "night without headlights: warnings" : "night without headlights (Headlights unbound: no warning)");
                }
                if (controls_assigned(CTL_HEADLIGHTS)) {
                    char key[64], text[128];
                    controls_binding_text(CTL_HEADLIGHTS, key, sizeof(key));
                    hud_message(lang_tr("Headlights Are Now Required"), 3);
                    /* Each part through the dictionary, the key's name too (sub_46B7D0). */
                    snprintf(text, sizeof(text), "%s %s", lang_tr("Turn On Headlights:"), lang_tr(key));
                    hud_message(text, 3);
                }
                warn = 1;
            } else {
                hud_message_remove(lang_tr("Headlights Are Now Required"));
                hud_message_remove_containing(lang_tr("Turn On Headlights:"));
                disqualify("Driving In Dark Without Headlights");
                light_note("Disqualified: Driving In Dark Without Headlights");
            }
        }
    }
    g_dark_was = warn;
}

/* ---------- The player's steward at 40 Hz (sub_46B7D0 as a landmark, spec_penalites 3) ----------
   For the player's car driven by the player, in this order: the pit lane speed, the cut track, the wrong way, the blue
   flag, the headlights (above), then the caution rules. Its state: g_speeding and g_pit_zone, g_cut_*, g_wrong, g_blue_*
   (with g_dark_*), declared with the caution's. */

/* The game's session phase (spec_seances 1): 0 before, 3 formation, 4 lights, 5 green, 6 caution (states 1 to 5), 8 the
   checkered flag out or the session over. A test day is green throughout. */
static int game_phase(void) {
    const Session *s = session();
    if (!g_session_count) return 0;
    if (s->kind == SES_TEST) return 5;
    if (s->kind != SES_RACE) return g_over ? 8 : g_green ? 5 : 0;
    if (g_checkered || ai_checkered()) return 8;
    if (g_green) return g_yel != YEL_NONE && g_yel != YEL_RESTART ? 6 : 5;
    if (g_lights_t0 >= 0) return 4;
    if (g_recon == 1) return 0;
    if (g_recon == 2) return 1;
    return g_race_started && g_start_mode != START_STANDING ? 3 : 2;
}

/* The rules' common test (sub_469EA0): Flag Rules at least level, a phase of 3, 5, 6 or 8, a car neither finished nor
   disqualified (a finished car stays judged in qualifying). */
static int rules_on(int level) {
    int ph = game_phase(), st = g_finish_status, qual = g_session_count && session()->kind == SES_QUALIFY;
    if (flag_rules() < level) return 0;
    if ((st == 1 || st == 3) && !(st == 1 && qual)) return 0;
    return ph == 3 || ph == 5 || ph == 6 || ph == 8;
}

/* The pit lane speed judged where the car leaves the speed zone, and at its flag (sub_46A250, spec_penalites 5.3). */
static void speeding_judge(void) {
    float a = scoring("PitSpeedingAllowance", 4.0f);
    if (!(g_speeding > 0)) return;
    if (a < g_speeding && flag_rules() != 0) {
        int k = (int)((g_speeding - a) / (a * 5.0f));
        if (race_session_is_race()) {
            if (k <= 0) give_penalty("Speeding In Pitlane", PEN_DRIVE_THROUGH, 0, 0);
            else give_penalty("Speeding In Pitlane", PEN_STOP_GO, 10, 0);
        } else {
            fine("Speeding In Pitlane", (float)k * 50.0f + 100.0f);
        }
    }
    g_speeding = 0;
}

/* The end of a cut (spec_penalites 3.2): its score, the warning or the penalty, the lap that will not count. */
static void cut_end(const AiTrackHere *h, const float vel[3]) {
    int race = race_session_is_race(), place = race_place();
    float g = 0, s, vl = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]), dv = 0;
    g_cut_on = 0;
    if (race && place < g_cut_place) g = 0.725f * (float)(g_cut_place - place);
    if (g_cut_branch == 0 && h->branch == 0 && ai_ref_lap() > 0 && g_cut_time > 0) {
        float d = h->ref_t - g_cut_t0 + (float)(g_lap - g_cut_laps) * ai_ref_lap(), r = d / g_cut_time - 0.9f;
        if (r > 0) g += r * 0.375f;
        g += (d - g_cut_time) * 0.675f;
    }
    if (vl > 0) dv = (h->dir[0] * vel[0] + h->dir[1] * vel[1] + h->dir[2] * vel[2]) / vl;
    s = dv - 1.0f + g + g_cut_min;
    if (g_ruletest) {
        char note[160];
        snprintf(note, sizeof(note), "rules: cut end s=%.2f g=%.2f min=%.2f dv=%.2f time=%.2f t0=%.2f t1=%.2f br=%d/%d", s, g, g_cut_min, dv, g_cut_time,
                 g_cut_t0, h->ref_t, g_cut_branch, h->branch);
        say(note);
    }
    if (!(s > 1.75f) || flag_rules() < 1) return;
    if (race && (g_cuts > 1 || s > 2.75f)) give_penalty("Cut Track", PEN_STOP_GO, 10, 0);
    else warn("Cut Track");
    g_cuts++;
    /* The lap-open mark: outside a race it is never 0 (spec_seances 3.3). */
    if (!race || ai_player_mark() != 0) {
        ai_player_lap_spoil(1);
        g_lap_spoiled = 1;
        if (!race) say(lang_tr("Lap Will Not Count"));
    }
}

/* cos(heading, velocity) (sub_5957D0): the speed along the car's nose over its size, 0 at rest. */
static float heading_cos(const float rot[9], const float vel[3]) {
    float l = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    return l > 0 ? -(vel[0] * rot[6] + vel[1] * rot[7] + vel[2] * rot[8]) / l : 0;
}

/* The blue flag (spec_penalites 3.4): any session at the green, out of the lane, within 8 m of the cut limit, faster
   than 1 m/s, not in private qualifying, BlueFlags n >= 1 (the PLR's, 7: the series', 3 without, 0..6). */
static void blue_tick(float dt, float x, float v, const float pos[3], float v_prof, int tsec) {
    int n = (int)settings_value("BlueFlags", 7), race = race_session_is_race(), shown = g_blue_on, was = g_blue_car;
    AiBlue b;
    if (n >= 7) n = (int)scoring("BlueFlags", 3);
    if (n > 6) n = 6;
    g_blue_on = 0;
    if (g_in_pits || game_phase() != 5 || !(x < 8.0f) || !(v > 1.0f) || race_session_private() || n < 1) {
        g_blue_t = 0;
        memset(g_blue_bits, 0, sizeof(g_blue_bits));
        return;
    }
    memset(&b, 0, sizeof(b));
    memcpy(b.pos, pos, sizeof(b.pos));
    b.speed = v;
    phys_body_span(&b.len, 0);
    b.race = race;
    b.place = race_place();
    b.laps = g_lap;
    b.tsec = tsec;
    b.mark = ai_player_mark();
    b.radius = shown ? 105.0f : 100.0f;
    b.tau = n == 1 ? 0.5f : (float)(n - 1) * 0.2f + 0.1f;
    if (g_session_count && session()->kind == SES_QUALIFY) b.tau += b.tau;
    if (shown) b.tau += 0.18f;
    b.v_prof = v_prof;
    b.shown = shown;
    b.bits = g_blue_bits;
    g_blue_car = ai_blue_flag(&b);
    g_blue_on = g_blue_car >= 0;
    if (g_blue_on && g_blue_car == was && race) {
        float t0 = g_blue_t;
        g_blue_t += dt;
        if (flag_rules() != 0 && n > 1 && g_blue_t > 18.0f) {
            if (t0 <= 18.0f) {
                say(lang_tr("Blue Flag Warning: Move over soon or be penalized"));
            } else if (g_blue_t > 30.0f) {
                give_penalty("Ignored Blue Flags", PEN_DRIVE_THROUGH, 0, 0);
                g_blue_t = 0;
            }
        }
    } else {
        g_blue_t = 0;
    }
}

/* ---------- The player's caution rules (sub_468690 as a landmark, spec_drapeaux_joueur 2, 3) ----------
   Only the local player is judged; every rule measures the player J against F, the car it should follow in its file
   (the safety car for the head when it leads). */

static float wrap_half_l(float d, float L) {
    while (d > 0.5f * L) d -= L;
    while (d < -0.5f * L) d += L;
    return d;
}

/* A warning the judge shows again at each pass (level 3); its start goes to the log. */
static void q_warn(unsigned bit, const char *text) {
    hud_message(text, 3);
    g_q_warns |= bit;
    if (!(g_q_warns_prev & bit)) {
        int n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "msg: %s (t %.2f s)\n", text, g_clock);
        if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
        else g_msg_notes[g_msg_notes_len] = 0;
    }
}

/* "Stay Behind" (sub_467F50): "Formation Lap:" (phase 3 or before) or "Caution Lap:", the driver of F or "The Safety
   Car", and the line while the first file is in use; level 2, the last one taken off first. Shown only while the
   leader has laps to go, before the flag, when F is a car or the safety car leads; F is kept as announced either way.
   While the leader has laps to go, the messages holding "Stay Behind" and those holding "Stay Behind The Safety Car"
   (each through the dictionary) go first, before the flag's and F's checks; the text composed is looked up whole once
   more before it is posted (sub_467F50, 004681E5). Until 27 November 2026 the port took out only the first, after those
   checks, and posted the text without the last lookup. */
static void stay_behind(const AiQueueView *qv, int forced) {
    char text[160], name[48], team[32], cls[16];
    const char *shown;
    int f = qv->follow, oval = track_is_oval(), left;
    if (!forced && f == g_q_said) return;
    g_q_said = f;
    left = laps_total() > 0 ? laps_total() - leader_laps() : 1;
    if (left <= 0) return;
    hud_message_remove_containing(lang_tr("Stay Behind"));
    hud_message_remove_containing(lang_tr("Stay Behind The Safety Car"));
    if (game_phase() == 8 || !(f >= 0 || qv->sc_on)) return;
    /* Each part through the dictionary (sub_467F50): the lap's word, "Stay Behind" or "Stay Behind The Safety Car", the
       line ("(In Right Line)"...). */
    snprintf(text, sizeof(text), "%s ", lang_tr(game_phase() <= 3 ? "Formation Lap:" : "Caution Lap:"));
    if (f >= 0) {
        size_t l = strlen(text);
        ai_driver(f, name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        snprintf(text + l, sizeof(text) - l, "%s %s", lang_tr("Stay Behind"), name);
    } else {
        str_copy(text + strlen(text), sizeof(text) - strlen(text), lang_tr("Stay Behind The Safety Car"));
    }
    if (qv->file0) {
        size_t l = strlen(text);
        const char *side = qv->file == 1 ? (oval ? "(In Outside Line)" : "(In Right Line)") : (oval ? "(In Inside Line)" : "(In Left Line)");
        snprintf(text + l, sizeof(text) - l, " %s", lang_tr(side));
    }
    shown = lang_tr(text);
    hud_message(shown, 2);
    replay_message(g_clock, 0, shown, 2);
    {
        int n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "msg: %s (t %.2f s)\n", shown, g_clock);
        if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
        else g_msg_notes[g_msg_notes_len] = 0;
    }
}

/* The reminder (sub_4683F0): at most every 15 s. */
static void q_remind(const AiQueueView *qv) {
    if (g_clock - g_q_remind_t <= 15.0f) return;
    g_q_remind_t = g_clock;
    stay_behind(qv, 1);
}

/* "Lapped Field Under Yellow" (sub_468430): a 10 s stop/go with n laps taken off. */
static void q_lapped(int n) {
    char text[48];
    give_penalty("Lapped Field Under Yellow", PEN_STOP_GO, 10, n);
    if (n == 1) str_copy(text, sizeof(text), "1 Lap Also Deducted");
    else snprintf(text, sizeof(text), "%d Laps Also Deducted", n);
    /* The whole text through the dictionary (sub_468430). */
    say(lang_tr(text));
}

/* A passing penalty under the 100 s rule (sub_4684C0). */
static void q_passed(const char *why) {
    if (fabs(g_clock - g_q_pass_t) <= 100.0f) return;
    give_penalty(why, PEN_STOP_GO, 10, 0);
    g_q_pass_t = g_clock;
}

/* The player back to the tail of its file, keeping status 10 (sub_484F80). */
static void q_to_tail(void) {
    say(lang_tr("Driving Too Slow: Moved To End Of Line"));
    ai_yellow_to_tail();
}

static float formation_vf(void);

/* m: 0 the 40 Hz watch, 1 the green (rolling start, restart), 2 the flag, 3 the pit entry. */
static void queue_judge(float dt, int m) {
    AiQueueView qv;
    float vf = formation_vf(), slow_prev, pos[3], rot[9], vel[3], v, L;
    int ph = game_phase(), st = g_yinfo_status, keep, G, f;
    /* The four warnings come off: each shows only while its rule shows it again. */
    hud_message_remove_containing(lang_tr("Warning: Driving Too Slow"));
    hud_message_remove(lang_tr("Warning: Accelerating Too Early"));
    hud_message_remove(lang_tr("Warning: You Are Ahead Of The Car You Should Be Following"));
    keep = g_q_followable;
    g_q_followable = 1;
    slow_prev = g_q_slow_t;
    g_q_slow_t = 0;
    /* In the lane at the green or later (not at the pit entry's own judgement), outside a race, or done: out of the file. */
    if ((g_in_pits && m != 3 && ph >= 5) || !race_session_is_race() || g_finish_status != 0) {
        ai_player_queue_leave();
        g_q_head_t = 0;
        ai_player_followable(1);
        return;
    }
    if (g_in_pits && m != 3) {
        g_q_head_t = 0;
        ai_player_followable(1);
        return;
    }
    /* The player's car driven by the AI (Toggle AI Control): the preamble only (spec_drapeaux_joueur 2). */
    if (pl_ai()) {
        ai_player_followable(1);
        return;
    }
    G = g_yel == YEL_RESTART || (ph == 5 && (st == 9 || st == 10));
    if (!G) g_q_green_f = -9;
    if (!ai_queue_view(G && g_q_green_f != -9 ? g_q_green_f : -9, &qv)) {
        ai_player_followable(1);
        return;
    }
    L = qv.L > 1.0f ? qv.L : 1.0f;
    f = qv.follow;
    if (f != g_q_follow) {
        g_q_follow = f;
        g_q_follow_t = g_clock;
    }
    phys_body(pos, rot, vel);
    v = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    if (f == -2 && !qv.sc_on) {
        /* The head of the file without the safety car (3.3). */
        if (m != 0) {
            if (qv.nj > 0) q_lapped(qv.nj);
            g_q_head_t = 0;
        } else if (v >= 0.3f * vf || ph < 3) {
            if (v <= 2.0f * vf) {
                hud_message_remove(lang_tr("Warning: Accelerating Too Early"));
                g_q_head_t = 0;
            } else if (!G && g_yel != YEL_PENDING && g_yel != YEL_CLOSED && (qv.head_me || (qv.head_ok && qv.head_gap < 1.0f))) {
                q_warn(1, lang_tr("Warning: Accelerating Too Early"));
                g_q_head_t += dt;
                if (g_q_head_t > 5.0f || (g_q_head_t > 1.5f && v > 2.5f * vf)) {
                    g_q_head_t = -5.0f;
                    give_penalty("Accelerated Too Early", PEN_DRIVE_THROUGH, 0, 0);
                }
            }
        } else {
            q_warn(2, lang_tr("Warning: Driving Too Slow Under Yellow"));
            g_q_head_t += dt;
            if (g_q_head_t > 5.0f) {
                g_q_head_t = 0;
                if (!qv.last) q_to_tail();
            }
        }
        ai_player_followable(g_q_followable);
        return;
    }
    if (!qv.have_f) {
        ai_player_followable(g_q_followable);
        return;
    }
    /* Laps up on F (3.7). */
    if (qv.dn > 2 || (qv.dn == 2 && qv.sF < qv.sJ)) {
        disqualify("Lapped Field Multiple Times");
        return;
    }
    if (qv.dn < 0 || (qv.dn == 0 && qv.sF >= qv.sJ)) {
        /* Behind F: too slow (3.4). */
        float d = qv.sF - qv.sJ;
        if (m == 0 && !G) {
            if (d < 0) d += L;
            if (d > L) d -= L;
            if (d > 50.0f) q_remind(&qv);
            if (d <= 75.0f || qv.vF >= vf + 15.0f || g_clock - g_q_follow_t <= 3.0f || (f == -2 && g_clock - qv.sc_out_t <= 10.0f)) {
                g_q_prev = d;
            } else {
                if (slow_prev == 0) g_q_g0 = d;
                g_q_slow_t = slow_prev + dt;
                if (g_q_slow_t > 0.5f && d > g_q_g0) {
                    char text[96];
                    float x = (qv.sF - qv.sJ - L * (float)qv.dn) / (L > 1.0f ? L : 1.0f);
                    /* The warning and "Laps" through the dictionary (sub_468690). */
                    if (x > 0.5f) snprintf(text, sizeof(text), "%s (-%.1f %s)", lang_tr("Warning: Driving Too Slow"), x, lang_tr("Laps"));
                    else str_copy(text, sizeof(text), lang_tr("Warning: Driving Too Slow"));
                    q_warn(4, text);
                }
                if (g_q_slow_t > 9.5f) {
                    if (d < g_q_g0) {
                        g_q_g0 = d;
                        g_q_slow_t = 0;
                    } else if (qv.last) {
                        if (ph <= 3 && g_pen_n == 0 && d > 0.5f * L) {
                            give_penalty("Driving Too Slow", PEN_STOP_GO, 10, 0);
                            g_q_slow_t = -5.0f;
                        }
                    } else {
                        q_to_tail();
                        g_q_slow_t = 0;
                    }
                }
                g_q_followable = keep;
                if (d > 100.0f && d > g_q_g0 && d > g_q_prev && g_q_slow_t > 4.5f) g_q_followable = 0;
                g_q_prev = d;
            }
        }
    } else if (!G) {
        /* Ahead of F before the green (3.5). */
        float R = qv.sJ + wrap_half_l(qv.R - qv.sJ, L);
        g_q_followable = keep;
        if (qv.dn > 0 || R < qv.sJ) g_q_followable = 0;
        if (m == 0 || g_q_judged) {
            q_remind(&qv);
            q_warn(8, lang_tr("Warning: You Are Ahead Of The Car You Should Be Following"));
        } else {
            g_q_judged = 1;
            if (qv.dn <= 0) {
                const char *why = m == 1 ? "Illegally Passed Before Green" : m == 2 ? "Illegally Passed Before Finish"
                                  : qv.sF + 15.0f < qv.sJ ? "Illegally Passed Before Pit Entrance" : 0;
                if (why) q_passed(why);
            } else {
                q_lapped(qv.dn);
            }
        }
    } else if (!qv.f_crossed) {
        /* Ahead of F once the green is given, before the line: PassingBeforeLine (3.6). F past the line has left the
           file: the player then heads it and nothing is judged before the line. */
        if (qv.lamF > -qv.wl && qv.lamF < qv.wr && fabsf(qv.muF - qv.muJ) < 30.0f && !(qv.mean_ok && qv.vF_u <= 0.75f * qv.vmean_u)) {
            int rule = (int)scoring(track_is_oval() ? "PassingBeforeLineOval" : "PassingBeforeLineRoad", 0);
            int ok = rule == 3 || (rule == 1 && qv.lamJ > qv.lamF) || (rule == 2 && qv.lamJ < qv.lamF);
            if (ok) g_q_pass_t = g_clock;
            else q_passed("Illegally Passed Before Start/Finish");
        }
    }
    ai_player_followable(g_q_followable);
}

/* The 40 Hz watch's call (spec_drapeaux_joueur 2.1): under a caution (Flag Rules 2, states 2 to 7) the player in its
   file with status 10 (the port's 9 of state 6: the game keeps 10 and the files to the line); else, Flag Rules 1, the
   rolling formation, or the first lap of a rolling start before the line. */
static void queue_watch(float dt) {
    int ph = game_phase(), st = g_yinfo_status;
    g_q_warns_prev = g_q_warns;
    g_q_warns = 0;
    if (rules_on(2) && g_yel != YEL_NONE) {
        AiQueueView qv;
        int in = ai_queue_view(-9, &qv) && qv.in;
        if (g_yel >= YEL_CLOSED && ((st == 10 && in) || (g_yel == YEL_RESTART && st == 9))) queue_judge(dt, 0);
    } else if (flag_rules() >= 1) {
        if (ph == 3 ? (g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING) : (ph >= 5 && ph <= 7 && g_lap == 0 && st == 9))
            queue_judge(dt, 0);
    }
}

/* A judgement at the green (rolling start, restart): F is kept for the rule before the line. */
static void queue_green(void) {
    AiQueueView qv;
    queue_judge(0, 1);
    g_q_green_f = ai_queue_view(-9, &qv) && qv.have_f ? qv.follow : -9;
}

static void stew_tick(float dt) {
    float pos[3], rot[9], vel[3], v, x;
    AiTrackHere h;
    AiScore sc;
    int race = race_session_is_race();
    phys_body(pos, rot, vel);
    /* The car's place (the object's position), which the game's judge reads (sub_46B7D0). */
    place_of(pos, rot, pos);
    ai_player_score(pos, &sc);
    v = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    /* The pit lane speed: (|v| - limit)^1.5 dt over the speed zone. */
    if (g_in_pits) {
        float over = v - race_pit_vp();
        if (!g_pit_zone) g_speeding = 0;
        g_pit_zone = 1;
        if (over > 0) g_speeding += over * sqrtf(over) * dt;
    } else if (g_pit_zone) {
        g_pit_zone = 0;
        speeding_judge();
    }
    if (!ai_track_here(pos, sc.tsec, &h)) return;
    x = h.lat >= 0 ? h.lat - h.cut_r : -(h.lat + h.cut_l);
    /* The cut track: from more than 2.5 m past the cut limit back to within 1 m. */
    if (!rules_on(1) || g_yinfo_status == 10) {
        g_cut_on = 0;
    } else if (g_cut_on) {
        float c = heading_cos(rot, vel);
        if (c < g_cut_min) g_cut_min = c;
        g_cut_time += dt;
        if (x < 1.0f) cut_end(&h, vel);
    } else if (x > 2.5f) {
        g_cut_on = 1;
        g_cut_laps = g_lap;
        g_cut_place = race_place();
        g_cut_branch = h.branch;
        g_cut_t0 = h.ref_t;
        g_cut_time = 0;
        g_cut_min = heading_cos(rot, vel);
    }
    /* The wrong way: the metres driven against the next waypoint. */
    {
        float l = sqrtf(h.to_next[0] * h.to_next[0] + h.to_next[1] * h.to_next[1] + h.to_next[2] * h.to_next[2]);
        float s = vel[0] * h.to_next[0] + vel[1] * h.to_next[1] + vel[2] * h.to_next[2];
        if (s >= 0 || !(l > 0)) {
            g_wrong = 0;
        } else {
            float was = g_wrong;
            g_wrong -= s / l * dt;
            if (was <= 10.0f && g_wrong > 10.0f) say(lang_tr("Wrong Way"));
            if (flag_rules() >= 1 && g_wrong > 96.0f && (!race || g_finish_status != 1 || h.sector == 2)) disqualify("Wrong Way");
        }
    }
    blue_tick(dt, x, v, pos, h.v_prof, sc.tsec);
    dark_tick(dt, h.lat, h.road_l, h.road_r);
    if (race) queue_watch(dt);
}

static void steward_tick40(float dt) {
    g_dark_acc += dt;
    while (g_dark_acc >= 0.025f) {
        g_dark_acc -= 0.025f;
        if (g_driving && !g_rp_replay_mode && !g_rp_instant) stew_tick(0.025f);
    }
}

/* The end of a stop (sub_563220, spec_penalites 5.4): a player who entered a closed lane (no stop allowed there) gets
   ClosedPitPenalty's type (1, a drive-through, without the key; none outside 0..2), 0 s, "Pitted On Closed Pitlane". */
static void closed_pit_served(void) {
    int kind;
    if (g_pit_can_stop) return;
    kind = (int)scoring("ClosedPitPenalty", 1);
    if (kind >= 0 && kind <= 2) give_penalty("Pitted On Closed Pitlane", kind, 0, 0);
}
#include "simeval_end.h"

static void ruletest_step(void);

static void steward_update(float dt) {
    AiYellowInfo yi;
    AiYellow ay;
    int race = race_session_is_race(), oval = track_is_oval();
    if (!g_active) return;
    ai_yellow_info(&yi);
    if (yi.player_status == 10 && g_yinfo_status != 10) {
        /* Status 10 (sub_468350): the caution rules' fields start again; a longest line penalty is served by the place
           in the queue (sub_484B70): the player joins at its tail. */
        queue_enter();
        if (pen_count(PEN_LONGEST_LINE) > 0) pen_serve(PEN_LONGEST_LINE);
    }
    g_yinfo_status = yi.player_status;
    exit_light_step();
    time_remaining();
    /* On a client the incidents and the caution's cycle are the server's (sub_48A870 runs in sub_48B200, only where the
       session is decided): its local yellows and caution state come with its race control (net_follow). */
    if (g_green && g_net_mode != 2) incidents(race, oval);
    if (race && g_green && g_net_mode != 2) caution_cycle(&yi, oval);
    /* The player's flags and penalties: only while the player drives (sub_46B7D0, spec_controle_ia 4.9). */
    if (!pl_ai()) steward_tick40(dt);
    /* Each second, the files' upkeep announces a new car to follow (sub_486690 -> sub_482490). */
    /* ArcadeSupport at a rolling start: no upkeep in the formation (sub_48B200, spec_petits_systemes 1). */
    if (race && yi.player_in && g_driving && !pl_ai() && g_clock >= g_q_announce_t &&
        !(g_arcade && game_phase() == 3 && (g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING))) {
        AiQueueView qv;
        g_q_announce_t = g_clock + 1.0f;
        if (ai_queue_view(-9, &qv)) stay_behind(&qv, 0);
    }
    (void)oval;
    memset(&ay, 0, sizeof(ay));
    ay.state = race ? g_yel : YEL_NONE;
    ay.pits_closed = race && pits_closed_now();
    ay.freeze = g_yel_freeze;
    ay.double_file = g_yel_double;
    ay.vf = formation_vf();
    ay.vp = race_pit_vp();
    ay.player_laps = g_lap;
    ay.player_out = g_finish_status != 0;
    ai_set_yellow(&ay);
    ruletest_step();
    /* The ovals' caution lamps (sub_487D30, spec_circuits 11.2): 2 in a stopped session (the game's phase 7, which a
       solo session never reaches), off before the green, else lit in the caution's states 1 to 5 (not at the restart). */
    {
        int ph = game_phase();
        track_caution_lights(ph == 7 ? 2 : ph < 5 ? 0 : race && g_yel >= YEL_PENDING && g_yel <= YEL_LAST ? 1 : 0);
    }
}

/* Flags shown to the player, with the caution's state as text. */
static int local_yellow_at(float pd);

int race_flags(char *text, size_t cap) {
    int f = 0;
    if (text && cap) text[0] = 0;
    if (!g_active) return 0;
    if (race_session_is_race() && g_yel != YEL_NONE) {
        static const char *const names[] = {"", "FULL COURSE YELLOW", "FULL COURSE YELLOW - PITS CLOSED",
                                            "FULL COURSE YELLOW - PITS OPEN (LEAD LAP)", "FULL COURSE YELLOW - PITS OPEN",
                                            "GREEN FLAG NEXT LAP", "GREEN FLAG"};
        f |= g_yel == YEL_RESTART ? RACE_FLAG_GREEN : RACE_FLAG_CAUTION;
        if (text && cap) {
            if (g_yel == YEL_PENDING && g_yel_close) str_copy(text, cap, names[YEL_CLOSED]);
            else if (g_yel == YEL_CLOSED && !g_yel_close) str_copy(text, cap, names[YEL_PENDING]);
            else if (g_yel == YEL_LAST && g_yel_double) str_copy(text, cap, "DOUBLE-FILE RESTART - GREEN FLAG NEXT LAP");
            else str_copy(text, cap, names[g_yel]);
        }
    }
    if (g_driving && g_green) {
        AiScore me;
        player_score(&me);
        if (local_yellow_at(me.dist)) f |= RACE_FLAG_YELLOW;
    }
    if (g_blue_on) f |= RACE_FLAG_BLUE;
    return f;
}

/* A local yellow at that lap distance (the lap distance cut on the line): a yellow zone from 30 m behind to 300 m ahead,
   with the session's LocalYellows. */
static int local_yellow_at(float pd) {
    float L = track_lap_length();
    int k;
    if (!g_active || !g_green || scoring(track_is_oval() ? "LocalYellowsOval" : "LocalYellowsRoad", 1) <= 0) return 0;
    for (k = 0; k < SEV_CARS - 1; k++) {
        float ahead;
        if (!(g_local_until[k] > g_clock)) continue;
        ahead = g_local_d[k] - pd;
        if (L > 1.0f) {
            while (ahead < -0.5f * L) ahead += L;
            while (ahead >= 0.5f * L) ahead -= L;
        }
        if (ahead > -30.0f && ahead < 300.0f) return 1;
    }
    return 0;
}

/* race_flag_debug without its times (us), for the "simlog" lines (race_simlog, below). */
static int g_dbg_no_time;
static int g_simlog_every;
static unsigned g_simlog_step;
static char *g_simlog_buf;
static size_t g_simlog_len, g_simlog_cap;

int race_flag_debug(char *out, size_t cap) {
    char sc[320];
    AiYellowInfo yi;
    if (!out || !cap) return 0;
    ai_lead_debug(sc, sizeof(sc));
    ai_yellow_info_peek(&yi);
    {
        float worst = 0;
        int k;
        for (k = 0; k < SEV_CARS; k++) worst = sim_fmaxf(worst, g_sev[k]);
        /* sev = player / heaviest car / sum over the field at the last 0.07 s look. */
        /* The player's car: where it is, the ground under it (track_height from 2 m above), its up axis, in the car. */
        float gy = 0;
        int ground = track_height(g_pos[0], g_pos[2], g_pos[1] + 2.0f, &gy, 0);
        /* The order as placed: per row the car (P the player), laps / timing sector / lap-open mark / scoring distance. */
        char ord[24 * race_field_n()];
        RaceStanding st[race_field_n()];
        int n = race_standings(st, race_field_n()), used = 0;
        ord[0] = 0;
        for (k = 0; k < n && used < (int)sizeof(ord) - 24; k++) {
            AiScore c;
            char who[12];
            if (st[k].ai >= 0) {
                ai_score(st[k].ai, &c);
                snprintf(who, sizeof(who), "%d", st[k].ai);
            } else {
                c = g_pl_score;
                str_copy(who, sizeof(who), "P");
            }
            used += snprintf(ord + used, sizeof(ord) - (size_t)used, "%s%s:%d/%d/%d/%.0f", k ? "," : "", who, st[k].laps, c.tsec, c.mark, c.hold);
        }
        /* The player's collision passes since the last line: passes / contact records / strongest impulse (N s) / time (us). */
        int co_p, co_r;
        float co_j;
        unsigned co_us;
        /* The track's free objects since the last line: awake now / wakes / taken away / time in their passes (us). */
        int ob_a, ob_h, ob_r;
        unsigned ob_us;
        phys_coll_stats(&co_p, &co_r, &co_j, &co_us);
        /* The AI cars' passes the same way (spec_annexes_physique 9): passes / track tests / records / time (us); the
           failures' time scale s of the session. */
        int ai_p, ai_t, ai_r;
        unsigned ai_us;
        phys_ai_coll_stats(&ai_p, &ai_t, &ai_r, &ai_us);
        objects_stats(&ob_a, &ob_h, &ob_r, &ob_us);
        if (g_dbg_no_time) co_us = ai_us = ob_us = 0;
        snprintf(out, cap, "Y=%d n=%d pcl=%d scl=%d ref=%d/%d extra=%d q=%d lin=%d rdy=%d pl=%d/%d sev=%.2f/%.2f/%.2f blue=%d fl=%d "
                 "pp=%.1f/%.2f/%.1f gy=%.2f/%d up=%.2f drv=%d slot=%d co=%d/%d/%.0f/%u aic=%d/%d/%d/%u fs=%.2f "
                 "wx=%d:%02d/x%.2f/%.2f/%.2f/%.2f/%.3f/%.3f/%.2f ob=%d/%d/%d/%u ord=%s | %s", g_yel,
                 g_yel_n, g_yel_lap0, yi.sc_laps, yi.sc_at_ref, yi.sc_ref_extra, g_extra_laps, yi.queued, yi.leader_in, yi.ready, yi.player_status,
                 yi.player_follow, g_sev[SEV_CARS - 1], worst, g_sev_sum, g_blue_on, race_flags(0, 0), g_pos[0], g_pos[1], g_pos[2], gy, ground,
                 g_rot[4], g_driving, g_weekend.grid_slot, co_p, co_r, co_j, co_us, ai_p, ai_t, ai_r, ai_us, failure_scale(),
                 (int)(weather_day_seconds() / 3600.0), (int)(weather_day_seconds() / 60.0) % 60, weather_scale(), weather_air(),
                 weather_track(), weather_rain(), weather_wet_on(), weather_wet_off(), weather_clouds(), ob_a, ob_h, ob_r, ob_us, ord, sc);
    }
    return 1;
}

/* Pit lane speed limit by session: RacePitKPH for test days, warm-ups and races, NormalPitKPH otherwise. */
float race_pit_limit_kph(void) {
    int kind = g_session_count ? session()->kind : SES_TEST;
    int racing = kind == SES_TEST || kind == SES_WARMUP || kind == SES_RACE;
    /* The rules' four levels (GDB, season, DefaultScoring, root), 80 without. */
    float kph = g_active ? scoring(racing ? "RacePitKPH" : "NormalPitKPH", 0) : 0;
    if (kph <= 0) kph = g_weekend.pit_kph[racing];
    return kph > 0 ? kph : 80.0f;
}

/* The lane's limit Vp as the game keeps it (flt_9D4B6C, sub_489470): a float, the rules' km/h times 0.2777777777777778
   in double (game_kph_ms); 80 km/h gives 22.222221 m/s, one float under 80 / 3.6f. Every reader of the lane's limit
   takes it: the player's pit limiter and messages, the steward's speeding judge (sub_46B7D0), the incidents' lane
   threshold (sub_48A870), the AI's line speed in the lane, its wp_wpse point and its caps' floor (sub_425CC0,
   sub_429D50, sub_42C020), the formation's and the caution's files. */
float race_pit_vp(void) {
    return game_kph_ms(race_pit_limit_kph());
}

/* "Pit Speed Limit: N kph" (mph with Speed Units 0), said to the player's car when it has no pit limiter (SpeedLimiter
   0): at the lane's entry (sub_560290) and when the player gets in in the lane (sub_4BC3B0). "Pit Speed Limit:" and the
   unit go through the dictionary; N is Vp x 3.6 (x 2.236936292054402 in mph) rounded to the nearest integer, ties to even:
   sub_481B70 is an x87 FISTP, which rounds in the unit's rounding mode (to the nearest: Direct3D 9 sets the precision,
   not the rounding), whatever the precision of the product. At 80 km/h 79.99999695 gives 80 kph (50 mph), at 100 km/h
   100, at 60 km/h 60. The real game shows 80 entering the lane (the user's check of 27 November 2026), where the reading
   of 23 November took the conversion for a truncation (79 at the steps' 53 bits): read again on 27 November 2026,
   spec_commandes 23.5. */
static void say_pit_speed_limit(void) {
    int kph = settings_value("Speed Units", 1) > 0.5f;
    double p = (double)race_pit_vp() * (kph ? 3.6 : 2.236936292054402);
    char text[96];
    snprintf(text, sizeof(text), "%s %d %s", lang_tr("Pit Speed Limit:"), (int)lrint(p), lang_tr(kph ? "kph" : "mph"));
    say(text);
}

static int pit_exit_open(void);

/* The pits open to the player (sub_55E1C0): always without ClosePits; with it, closed while the caution is pending
   and in its state 2; in state 3 open to a car at most a lap down, and with exactly one lap down not behind the
   leader on the lap distance. */
static int pits_open_player(void) {
    RaceStanding st[race_field_n()];
    int n, d;
    if (!race_session_is_race() || !g_yel_close) return 1;
    if (g_yel == YEL_PENDING || g_yel == YEL_CLOSED) return 0;
    if (g_yel != YEL_LEAD) return 1;
    n = race_standings(st, race_field_n());
    if (n < 1) return 1;
    d = st[0].laps - g_lap;
    if (d > 1) return 0;
    if (d <= 0) return 1;
    {
        AiScore me, ld;
        player_score(&me);
        if (st[0].ai >= 0) ai_score(st[0].ai, &ld);
        else ld = me;
        return me.dist >= ld.dist;
    }
}

/* The pit object's part of the entry into the lane (sub_560290 for every car, whoever drives it; spec_stands 8.3):
   the stop's state 2, the crew shown on the stall; the time stands for the request when none was made. */
static void pit_object_in(void) {
    if (game_phase() != 3) g_pl_approach = 1;
    if (g_pit_state != PIT_SERVICE) {
        if (g_pit_state != PIT_REQUESTED) g_pit_request = g_clock;
        g_pit_state = PIT_APPROACH;
        crew_show();
    }
    g_pit_mark = 1;
}

/* Entering the pit lane (sub_560290, spec_penalites 5.1): every car is coming in for service, asked for or not (the
   entry time then stands for the request). The stop is allowed when the pits are open to the player ("Warning: Entered
   Closed Pitlane (Cannot Make Pitstop)" otherwise); the entry is under green without a caution; a car without a pit
   limiter is told the lane's limit; outside a race a timed lap is spoiled (sub_467F20). */
static void pit_lane_in(void) {
    int asked = g_pit_state == PIT_REQUESTED;
    pit_object_in();
    g_pit_can_stop = pits_open_player();
    if (!g_pit_can_stop) warn("Entered Closed Pitlane (Cannot Make Pitstop)");
    g_pit_green = !race_session_is_race() || g_yel == YEL_NONE;
    /* In the queue: judged at the pit entry (m = 3), before the lane takes it out of its file. */
    if (g_yinfo_status == 10) queue_judge(0, 3);
    g_pit_stopped = 0;
    /* The car's SpeedLimiter, not its switch (byte_B1D6BC, the player's object +0x278C). Until 23 November 2026 the port
       said it whenever the switch was off, untranslated, rounded from km/h (50 mph at 80 km/h where the game says 49). */
    if (!phys_has_speed_limiter()) say_pit_speed_limit();
    if (!race_session_is_race() && ai_player_mark() == 2) {
        ai_player_lap_spoil(0);
        g_lap_spoiled = 1;
    }
    /* Automatic Pit Menu: the entry event, with the request event when the car had not asked. */
    hud_pit_event(0);
    if (!asked) hud_pit_event(1);
}

/* The pit object's part of the exit from the lane (sub_560490 for every car, whoever drives it: sub_482890 calls it at
   the XPITOUT polygon): the stop's state back to 0, the crew and the lane worker hidden. Until 22 November 2026 the
   port did it for the player's car driven by the player only: under the AI the worker of the getting in stayed in the
   lane for the rest of the session. */
static void pit_object_out(void) {
    g_pl_approach = 0;
    if (g_pit_state == PIT_LEAVING || g_pit_state == PIT_APPROACH) g_pit_state = PIT_NONE;
    g_garage4 = 0;
    g_pit_mark = 0;
    g_worker.state = 0;
}

/* The exit from the lane under the exit's red light (sub_560490, for the types 0 and 1, spec_drapeaux_joueur 1): the
   player disqualified in a race ("Exiting Pits Under Red"), fined 100 credits elsewhere; the AI driving the player's car
   disqualified in a race without a message or a debit (sub_467D60: its status 3; the text and the credits are the
   human's), nothing outside a race (sub_467030 fines the type 0 only). */
static void exit_under_red(void) {
    if (pit_exit_open() || flag_rules() == 0) return;
    if (!pl_ai()) {
        if (race_session_is_race()) disqualify("Exiting Pits Under Red");
        else fine("Exiting Pits Under Red", 100.0f);
    } else if (race_session_is_race() && g_finish_status != 3) {
        car_done(3, 0);
        ai_player_queue_leave();
        ai_note("aitoggle: out of the pits under the exit's red light: disqualified (Exiting Pits Under Red), no message");
    }
}

/* Leaving the pit lane (sub_560490, spec_penalites 5.2): under the exit's red light a disqualification in a race, a
   fine of 100 credits elsewhere; a car that went through without stopping, having come in under green, serves its first
   drive-through. The pit lane's speed is judged by the steward where the car leaves the speed zone. */
static void pit_lane_out(void) {
    exit_under_red();
    if (!g_pit_stopped && g_pit_green && pen_count(PEN_DRIVE_THROUGH) > 0) pen_serve(PEN_DRIVE_THROUGH);
    g_pit_can_stop = g_pit_green = 1;
    hud_pit_exit();
    pit_object_out();
}

/* ---------- The player's pit crew, lane worker and box outline (pitcrew.cpp, onscreen.cpp; spec_stands 8.2 to 8.7)
   The game makes them for the local player's car only. The crew (STARTBOX.GMT) stands at the stall from the request (or
   the lane's entry) until the stop's state is 0 again; the lane worker stands in the lane beside the garage, holding the
   car (state 1) until no car of the lane is less than 5.5 s away at a whole second of the state 4, then waving (2); the
   box outline is drawn round the stall (states 1 and 2) and round the grid slot (reconnaissance, or 30 s into a
   formation lap before a standing start) while the car is not lined up. */

/* The game's stop state of the player's car (the pit object's +2020): 1 asked, 2 in the lane for the stall, 3 the
   service, 4 done, and 4 too once placed in its garage (sub_47FA60) until it leaves the lane (sub_560490). */
static int stop_state(void) {
    switch (g_pit_state) {
    case PIT_REQUESTED:
        return 1;
    case PIT_APPROACH:
        return 2;
    case PIT_SERVICE:
        return 3;
    case PIT_LEAVING:
        return 4;
    default:
        return g_garage4 && g_in_pits ? 4 : 0;
    }
}

static int aid_line_nearest(const float pos[3], int hint);

/* The lane worker's place (sub_55C870): from the garage spot, the lane's nearest point (a point of the lane, else none)
   and its direction d to the next; none when the garage faces along the lane (|d.f| > 0.8); the left worker when
   (f x d).y <= 0, else the right one; at the garage's place along the lane, a quarter of the garage's offset from the
   line across it (2.25 m at least, its side kept), 0.05 x a draw in x and z, turned to face across the lane (its x along
   d, d turned back when the offset is negative) with 0.05 x a draw more, on the ground. Three draws of the game's table
   are made whenever a lane point is found (the port's game_rand_u, gamerand.h). */
static void worker_place(void) {
    float g[3], gyaw, f[3], d[3] = {0, 0, 0}, len, along, across, s, pos[3], yaw, y, n[3];
    int i, best = -1, count = track_line_count();
    TrackPoint p, q;
    float bd = 1.0e30f;
    g_worker.side = -1;
    if (g_spawn_spot < 0 || !track_garage(g_spawn_pit, g_spawn_spot, g, &gyaw)) return;
    for (i = 0; i < count; i++) {
        float dd;
        if (!track_line(i, &p) || p.branch == 0) continue;
        dd = (p.x - g[0]) * (p.x - g[0]) + (p.y - g[1]) * (p.y - g[1]) + (p.z - g[2]) * (p.z - g[2]);
        if (dd < bd) {
            bd = dd;
            best = i;
        }
    }
    if (best < 0 || !track_line(best, &p) || p.next < 0 || !track_line(p.next, &q)) return;
    d[0] = q.x - p.x;
    d[1] = q.y - p.y;
    d[2] = q.z - p.z;
    len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len > 0) {
        for (i = 0; i < 3; i++) d[i] /= len;
    }
    f[0] = -sim_sinf(gyaw);
    f[1] = 0;
    f[2] = -sim_cosf(gyaw);
    if (fabsf(d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) > 0.8f) return;
    g_worker.side = f[2] * d[0] - f[0] * d[2] <= 0 ? 0 : 1;
    along = (g[0] - p.x) * d[0] + (g[1] - p.y) * d[1] + (g[2] - p.z) * d[2];
    across = (g[0] - p.x) * p.px + (g[1] - p.y) * p.py + (g[2] - p.z) * p.pz;
    s = across * 0.25f;
    if (s >= 0 && s < 2.25f) s = 2.25f;
    else if (s <= 0 && s > -2.25f) s = -2.25f;
    pos[0] = p.x + p.px * s + d[0] * along + 0.05f * (2.0f * game_rand_u() - 1.0f);
    pos[1] = p.y + p.py * s + d[1] * along;
    pos[2] = p.z + p.pz * s + d[2] * along + 0.05f * (2.0f * game_rand_u() - 1.0f);
    if (s < 0) {
        for (i = 0; i < 3; i++) d[i] = -d[i];
    }
    yaw = 0.05f * (2.0f * game_rand_u() - 1.0f) - sim_atan2f(d[2], d[0]);
    if (track_height(pos[0], pos[2], pos[1] + 8.0f, &y, n)) pos[1] = y;
    memcpy(g_worker.pos, pos, sizeof(pos));
    memset(g_worker.rot, 0, sizeof(g_worker.rot));
    g_worker.rot[0] = sim_cosf(yaw);
    g_worker.rot[2] = -sim_sinf(yaw);
    g_worker.rot[4] = 1.0f;
    g_worker.rot[6] = sim_sinf(yaw);
    g_worker.rot[8] = sim_cosf(yaw);
}

/* At 53 bits, as the game's world pass runs them (sub_4625A0's tree; spec_multicorps 23): the pit workers
   (sub_55C740, sub_55E270). Evaluated so on the PC (simeval.h, PORT_AI_FLOAT_EVAL), until simeval_end.h; the rest of
   this file as the game's frame, at Direct3D's 24 bits (in float). */
#include "simeval.h"
/* Once a second of the state 4 (sub_55E270): with d the lane's direction at the car's point, another car of the lane
   that would reach the car's place along d in 0 to 5.5 s keeps the worker holding (2 -> 1); none, he waves (1 -> 2). */
static void worker_second(void) {
    float d[3], my, len;
    int i, n = ai_count(), coming = 0, wp;
    TrackPoint p, q;
    if (g_worker.side < 0 || g_worker.state == 0) return;
    wp = aid_line_nearest(g_pos, g_worker.hint);
    g_worker.hint = wp;
    if (wp < 0 || !track_line(wp, &p) || p.next < 0 || !track_line(p.next, &q)) return;
    d[0] = q.x - p.x;
    d[1] = q.y - p.y;
    d[2] = q.z - p.z;
    len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len > 0) {
        for (i = 0; i < 3; i++) d[i] /= len;
    }
    my = g_pos[0] * d[0] + g_pos[1] * d[1] + g_pos[2] * d[2];
    for (i = 0; i < n; i++) {
        float pos[3], rot[9], vel[3], v;
        if (!ai_in_lane(i) || !ai_rival(i, pos, rot, vel)) continue;
        v = vel[0] * d[0] + vel[1] * d[1] + vel[2] * d[2];
        if (v != 0) {
            float t = (my - (pos[0] * d[0] + pos[1] * d[1] + pos[2] * d[2])) / v;
            if (t > 0 && t < 5.5f) coming = 1;
        }
    }
    if (!coming && g_worker.state == 1) {
        g_worker.state = 2;
        g_worker.clock = 0;
    } else if (coming && g_worker.state == 2) {
        g_worker.state = 1;
        g_worker.clock = 0;
    }
}

/* The car's frame for the crew: its turn and its point R (the AIW point of the car, sub_595520). */
static void car_ref_frame(float f[12]) {
    float q[2];
    int k;
    phys_aiw_q(spin_front_z(0), q);
    memcpy(f, g_rot, 9 * sizeof(float));
    for (k = 0; k < 3; k++) f[9 + k] = g_pos[k] + q[0] * g_rot[k] + q[1] * g_rot[6 + k];
}

/* The lane's test at the end of sub_563750, whoever drives the car (spec_stands 14.1, 14.7): a pit object marked in the
   lane whose vehicle's waypoint (sub_593F50, the game's search of sub_41AEE0 from the waypoint kept, at the car's place,
   the 40 Hz object's position) is not a point of the lane (wp_branchID 1) looks again without a starting point; still
   not one, the lane is left as at its exit line but without its true exit's part (sub_560490 with 0): the stop's
   state 0 whatever it was (the crew hidden, sub_562B80), the mark cleared, the exit's red light judged, the lane worker
   hidden. A car put in its garage (after the AI's stop, sub_42C020 state 12, or placed again, sub_47FA60 ->
   sub_55E180) is in the state 4 marked in the lane: where the garage's nearest waypoint is not a lane point, its crew
   goes at the next whole second; where it is one, the crew stays. Until 22 November 2026 the port had no such test. */
static void pit_lane_test(void) {
    float x[3], d[3];
    TrackPoint p;
    int wp, k;
    if (!g_pit_mark) return;
    player_place(x);
    for (k = 0; k < 3; k++) d[k] = x[k] - g_pit_wp_at[k];
    if (g_pit_wp < 0 || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 0.0625f) {
        g_pit_wp = aid_line_nearest(x, g_pit_wp);
        memcpy(g_pit_wp_at, x, sizeof(x));
    }
    if (g_pit_wp >= 0 && track_line(g_pit_wp, &p) && p.branch == 1) return;
    g_pit_wp = aid_line_nearest(x, -1);
    memcpy(g_pit_wp_at, x, sizeof(x));
    wp = g_pit_wp;
    if (wp >= 0 && track_line(wp, &p) && p.branch == 1) return;
    {
        char line[160];
        snprintf(line, sizeof(line), "pitobj: t=%.2f the car's waypoint %d (branch %d) is not a lane point: the lane left (stop %d -> 0)",
                 g_clock, wp, wp >= 0 && track_line(wp, &p) ? p.branch : -1, stop_state());
        ai_note(line);
    }
    g_pit_state = PIT_NONE;
    g_pit_ai_stop = 0;
    g_pit_arrived = 0;
    exit_under_red();
    pit_object_out();
}

/* Each step, whoever drives the car (sub_563750 runs for every car): the lane's test (every step in the states 1 to
   3, at each whole second in the states 0 and 4: sub_563750 returns at once otherwise); the crew by the stop's state;
   the worker's clock in the state 2 (sub_55C740), the test at each whole second of the state 4 (sub_563750: the step
   counter modulo 360 of the game's 1/360 s steps). A journal line at each change of the stop's state, the crew or the
   worker. */
static void crew_step(float dt) {
    int st, was_shown = g_crew.shown, was_served = g_crew.served, was_state;
    static int worker_was, journal_state;
    was_state = journal_state;
    st = stop_state();
    if ((st >= 1 && st <= 3) || floorf(g_clock) != floorf(g_clock - dt)) pit_lane_test();
    st = stop_state();
    /* Only a change of the state through sub_562E30 moves the crew (sub_562B80): to 1 or 2 shown on the stall, to 0
       hidden; the placements' direct writes leave it (crew_placed). */
    if (st != g_crew.state) {
        if (st == 1 || st == 2) {
            crew_show();
        } else if (st == 0) {
            g_crew.shown = 0;
            g_crew.served = 0;
            if (g_crew.called) g_crew.ended = CREW_ENDED_HIDDEN;
            g_crew.called = 0;
        }
    }
    if (g_pit_state == PIT_SERVICE && g_pit_t0 != g_crew.t0) {
        g_crew.t0 = g_pit_t0;
        car_ref_frame(g_crew.car);
        g_crew.served = 1;
    }
    if (g_crew.shown && !g_crew.served && st == 2 && g_crew.t_app < 0) {
        /* the car comes in its lane: the animated crew's lollipop man waves it in from 30 m (crew.h CrewView.app) */
        float spos[3], syaw;
        if (track_pit(stall_pit(), spos, &syaw)) {
            SlotOffset o;
            slot_offset(spos, syaw, &o);
            if (o.dist3 < 30.0f) g_crew.t_app = g_clock;
        }
    }
    g_crew.state = st;
    if (g_worker.state == 2) g_worker.clock += dt;
    else g_worker.clock = 0;
    if (st == 4 && floorf(g_clock) != floorf(g_clock - dt)) worker_second();
    if (st != was_state || g_crew.shown != was_shown || g_crew.served != was_served || g_worker.state != worker_was) {
        char line[440];
        snprintf(line, sizeof(line), "pitobj: t=%.2f stop=%d crew=%d on_car=%d worker=%d/%d ai=%d in_pits=%d fuel=%.2f info=\"%s\"",
                 g_clock, st, g_crew.shown, g_crew.served, g_worker.side, g_worker.state, pl_ai(), g_in_pits, phys_fuel(),
                 st == 3 || was_state == 3 ? g_pit_timer_text : "");
        ai_note(line);
        worker_was = g_worker.state;
    }
    journal_state = st;
}
#include "simeval_end.h"

/* ---------- The pit menu of the MFD (spec_hud 8; sub_55DA90, sub_55E8D0, sub_55EF40, sub_55F620, sub_560670) ----------
   28 lines in the game's order, each shown when the HDV's [PITMENU] offers it. A line with one option is drawn but
   cannot be selected. Stop/go, tyres, driver and damage wrap round; fuel and the setup lines stop at their ends. */

enum {
    PL_STOPGO, PL_FUEL, PL_TIRES, PL_FTIRES, PL_RTIRES, PL_LTIRES, PL_RITIRES, PL_FL, PL_FR, PL_RL, PL_RR,
    PL_LFENDER, PL_RFENDER, PL_FWING, PL_RWING, PL_DRIVER, PL_WEDGE, PL_RADIATOR, PL_TRACKBAR,
    PL_PRESS, PL_RUBBER = PL_PRESS + 4, PL_DAMAGE = PL_RUBBER + 4, PL_COUNT
};
/* Wheels each tyre line changes: bit i is wheel i (LF RF LR RR), as phys_new_tyres takes them. */
static const int k_pl_wheels[PL_COUNT] = {0, 0, 15, 3, 12, 5, 10, 1, 2, 4, 8};
static const char *const k_corner_names[4] = {"FRONTLEFT", "FRONTRIGHT", "REARLEFT", "REARRIGHT"};

typedef struct PitLine {
    int visible, count, option, wrap;
    PhysSetting *set; /* setup lines: the garage setting the crew changes */
    /* The option on the car (the setup's, then what the last service set: sub_55EF40, sub_560670); a line Inc / Dec
       cannot move (the session's free settings, spec_stands 8.9). */
    int posed, locked;
} PitLine;
static PitLine g_pl[PL_COUNT];
/* The compound each wheel is held to (spec_stands 8.9, the vehicle's +15796..+15808): the setup's dry compound at the
   first menu of a qualifying, warm-up or race of the weekend; -1 none. */
static int g_cmp_hold[4] = {-1, -1, -1, -1};
/* The tyre lines the last service applied (bit l for line l): the jacks' calendar (sub_563220); the jacks' end. */
static int g_pit_jack_lines;
static float g_pit_jacks_end;
/* The drivers of the player's car (the vehicle's four names, sub_47D9D0, spec_stands 8.11): the player's name first,
   then the VEH's Driver2 to Driver4 (port's reading for the player's car: no installed VEH has a Driver2); the one at
   the wheel; the changes made in the session (<NumDriverChanges>). */
static char g_driver_name[4][64], g_driver_veh[64]; /* g_driver_veh: the VEH's Description (the stream's Vehicle=) */
static int g_driver_n = 1, g_driver_cur, g_driver_changes;

/* The current driver of the player's car (the chat's colour, sub_4BD200). */
static const char *player_driver_now(void) {
    return g_driver_cur >= 0 && g_driver_cur < g_driver_n ? g_driver_name[g_driver_cur] : g_driver_name[0];
}
static int g_driver_switch; /* the new driver's bit asks the other side to drive (sub_47F710 after the change) */
/* On the network the car's drivers are the records' (race_net_drivers): the DRIVER line's choice of one of them at a stop
   is a swap (g_net_pit_driver, then at the stop's end g_net_pit_swap and its time). */
static int g_net_drivers, g_net_pit_driver = -1, g_net_pit_swap = -1;
static double g_net_pit_at;

/* The VEH's Driver2..Driver4 (sub_47D9D0 reads Driver, then Driver1 to Driver4 into the four names, line by line). */
static void drivers_read(const char *veh_path) {
    uint8_t *text = 0;
    size_t size = 0;
    char team[8], cls[8];
    int k;
    memset(g_driver_name, 0, sizeof(g_driver_name));
    g_driver_veh[0] = 0;
    apps_driver(g_driver_name[0], sizeof(g_driver_name[0]), team, sizeof(team), cls, sizeof(cls));
    if (veh_path && veh_path[0] && read_file(veh_path, &text, &size) && text) {
        const char *p = (const char *)text, *end = p + size;
        while (p < end) {
            char line[256], *eq, *v;
            size_t n = 0;
            while (p < end && *p != '\n' && *p != '\r') {
                if (n + 1 < sizeof(line)) line[n++] = *p;
                p++;
            }
            while (p < end && (*p == '\n' || *p == '\r')) p++;
            line[n] = 0;
            if ((eq = strstr(line, "//")) != 0) *eq = 0;
            eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            v = str_trim(eq + 1);
            if (*v == '"') {
                char *q = strchr(++v, '"');
                if (q) *q = 0;
            }
            for (k = 2; k <= 4; k++) {
                char key[16];
                snprintf(key, sizeof(key), "Driver%d", k);
                if (strcasecmp(str_trim(line), key) == 0) str_copy(g_driver_name[k - 1], sizeof(g_driver_name[0]), v);
            }
            if (strcasecmp(str_trim(line), "Description") == 0) str_copy(g_driver_veh, sizeof(g_driver_veh), v);
        }
        free(text);
    }
    /* The drivers are the names in front without a gap (sub_4DBF60 counts up to the first empty one). */
    for (g_driver_n = 1; g_driver_n < 4 && g_driver_name[g_driver_n][0]; g_driver_n++) {
    }
    {
        /* The test word "telem" names its rows like the game's recorder: the VEH's Description, the GDB's TrackName. */
        char tn[96] = "";
        track_gdb_text("TrackName", tn, sizeof(tn));
        ai_telem_names(g_driver_veh, tn);
    }
    g_driver_cur = 0;
    g_driver_changes = 0;
    settings_driver_labels((const char (*)[64])g_driver_name, g_driver_n);
}

/* sub_47F770: another driver at the wheel; a name that changes during the session is a DriverChange of the results'
   stream ("Slot=%d Vehicle="%s" Old="%s" New="%s""), counted. */
static void driver_change(int n) {
    if (n < 0 || n >= g_driver_n) return;
    if (strcmp(g_driver_name[g_driver_cur], g_driver_name[n]) != 0) {
        char line[200];
        snprintf(line, sizeof(line), "Slot=%d Vehicle=\"%s\" Old=\"%s\" New=\"%s\"", g_weekend.grid_slot, g_driver_veh, g_driver_name[g_driver_cur], g_driver_name[n]);
        results_stream("DriverChange", g_clock, line);
        g_driver_changes++;
        results_driver_changes(0, g_driver_changes);
    }
    g_driver_cur = n;
    results_drivers(0, (const char (*)[64])g_driver_name, g_driver_n, g_driver_cur);
}
static int g_pl_sel = PL_FUEL;
static float g_pl_key_t = -100.0f;      /* clock of the last menu key: the crew waits 3 s while the page is shown */
static float g_fuel_min, g_fuel_step;    /* the fuel line's scale: FuelRange, from 0 with Relative Fuel Strategy */
static int g_stops_done;                 /* stops served this session: the next planned fuel and the PIT: line */
static char g_pit_desc[160];

static void damage_line(void);

void race_test_pitstop(float fuel, const float wear[4]) {
    float pos[3], yaw = 0;
    int k;
    if (!g_active || !g_driving || !track_pit(stall_pit(), pos, &yaw)) return;
    phys_set_fuel(fuel);
    /* Some body damage, for the DAMAGE line and the repair. */
    phys_test_body_damage(0.05f);
    damage_line();
    for (k = 0; k < 4; k++) phys_set_tyre_wear(k, wear[k]);
    if (g_pit_state == PIT_NONE) {
        g_pit_state = PIT_REQUESTED;
        g_pit_request = g_clock;
        crew_show();
        say(lang_tr("Pitstop Requested"));
        hud_pit_event(1);
    }
    phys_place_aiw(pos, yaw, spin_front_z(0));
    phys_halt();
    refresh_pose();
    g_eye_valid = 0;
    g_in_pits = 1;
    pit_lane_in();
    phys_set_pit_lane(1);
}

/* Test word "pitdrive" (port tool, main.c): the stop asked, the player's car put in the pit lane, back metres before its
   stall's mark along the stall's axis and side metres across (> 0 to the stall's right), standing, its heading the
   stall's; then main.c drives it in like a driver (forced inputs) and race_test_pit_probe gives what the service's start
   reads (pit_update: the car's point R against the mark, its heading, its speed, the stop's state). */
void race_test_pit_place(float back, float side) {
    float pos[3], yaw = 0, f[2], r[2];
    if (!g_active || !g_driving || !track_pit(stall_pit(), pos, &yaw)) return;
    f[0] = -sim_sinf(yaw);
    f[1] = -sim_cosf(yaw);
    r[0] = -f[1];
    r[1] = f[0];
    pos[0] += -f[0] * back + r[0] * side;
    pos[2] += -f[1] * back + r[1] * side;
    if (g_pit_state == PIT_NONE) {
        g_pit_state = PIT_REQUESTED;
        g_pit_request = g_clock;
        crew_show();
        say(lang_tr("Pitstop Requested"));
        hud_pit_event(1);
    }
    phys_place_aiw(pos, yaw, spin_front_z(0));
    phys_halt();
    refresh_pose();
    g_eye_valid = 0;
    g_in_pits = 1;
    pit_lane_in();
    phys_set_pit_lane(1);
}

void race_test_pit_driver(int n) {
    if (!g_active || n < 0 || n >= g_driver_n) return;
    g_pl[PL_DRIVER].option = n;
}

/* Test word "limitdrive" (port tool, main.c): the player's car put standing on a grid slot, in any session (a practice
   keeps its NormalPitKPH: the limiter's speed at the lane's limit, on a straight). */
void race_test_grid_put(int slot) {
    float pos[3], yaw = 0;
    if (!g_active || !g_driving || !track_grid(slot, pos, &yaw)) return;
    phys_place_aiw(pos, yaw, spin_front_z(0));
    phys_halt();
    refresh_pose();
    g_eye_valid = 0;
    phys_engine_start(1);
}

/* Test word "putwp" (main.c): the player's car put standing at pos (its point R there) with the heading yaw, the engine
   running at once. */
void race_test_put(const float pos[3], float yaw) {
    if (!g_active || !g_driving) return;
    phys_place_aiw(pos, yaw, spin_front_z(0));
    phys_halt();
    refresh_pose();
    g_eye_valid = 0;
    phys_engine_start(1);
}

static int g_lf_contacts; /* "lanefollow": the player's car records with a car logged (race_test_lane_put) */

/* Test word "lanefollow" (port tool, main.c): the player's car put standing in the pits: at its garage's spot (where the
   game's pack does not see it: within sqrt 3 m of it, sub_4245B0), or at pos with the heading yaw (its point R there),
   on the lane, its stop asked as race_test_pit_place asks it. */
void race_test_lane_put(const float pos[3], float yaw, int lane) {
    float at[3], ay = 0;
    if (!g_active || !g_driving) return;
    if (lane) g_lf_contacts = 1;
    if (lane == 2) {
        /* Out of its garage onto the pit branch: no longer in the pits. */
        g_in_pits = 0;
        phys_set_pit_lane(0);
    }
    if (lane) {
        memcpy(at, pos, sizeof(at));
        ay = yaw;
        if (g_pit_state == PIT_NONE) {
            g_pit_state = PIT_REQUESTED;
            g_pit_request = g_clock;
            crew_show();
            say(lang_tr("Pitstop Requested"));
            hud_pit_event(1);
        }
    } else if (!track_garage(g_spawn_pit >= 0 ? g_spawn_pit : 0, g_spawn_pit >= 0 && g_spawn_spot >= 0 ? g_spawn_spot : 0, at, &ay)) {
        return;
    }
    phys_place_aiw(at, ay, spin_front_z(0));
    phys_halt();
    /* The engine running at once (the placement stops it until StarterTiming): the script drives off at once. */
    if (lane) phys_engine_start(1);
    refresh_pose();
    g_eye_valid = 0;
    /* Put on the lane past the XPITIN line (lane 1), the car is in the pits; on the pit branch before it (lane 2), it
       crosses the line as it drives in. */
    if (lane == 2) return;
    if (lane && !g_in_pits) {
        g_in_pits = 1;
        pit_lane_in();
    }
    g_in_pits = 1;
    phys_set_pit_lane(1);
}

int race_test_pit_probe(RacePitProbe *p) {
    float pos[3], yaw = 0, fx, fz, rx, rz, q[2], ref[2], cx, cz, cl;
    SlotOffset o;
    if (!g_active || !track_pit(stall_pit(), pos, &yaw)) return 0;
    slot_offset(pos, yaw, &o);
    fx = -sim_sinf(yaw);
    fz = -sim_cosf(yaw);
    phys_aiw_q(spin_front_z(0), q);
    ref[0] = g_pos[0] + q[0] * g_rot[0] + q[1] * g_rot[6];
    ref[1] = g_pos[2] + q[0] * g_rot[2] + q[1] * g_rot[8];
    rx = ref[0] - pos[0];
    rz = ref[1] - pos[2];
    cx = -g_rot[6];
    cz = -g_rot[8];
    cl = sqrtf(cx * cx + cz * cz);
    p->along = o.along;
    p->across = o.across;
    p->side = rx * -fz + rz * fx;
    p->dist3 = o.dist3;
    p->dot = o.dot;
    p->turn = cl > 1e-4f ? (cx * -fz + cz * fx) / cl : 0; /* the car's nose towards the stall's right (sin of the angle) */
    p->speed = phys_speed();
    p->state = g_pit_state;
    p->arrived = g_pit_arrived;
    p->in_pits = g_in_pits;
    p->front_z = spin_front_z(0);
    {
        /* the outline's length, as it is drawn (phys_body_span) */
        float len = 0, wid = 0;
        phys_body_span(&len, &wid);
        p->outline_len = len + 0.25f;
    }
    return 1;
}

/* Test word "pitcall" (with "pittest"): the stop asked before the car is put on its box, as a driver asks it a lap
   before, so that the crew has come out when the car stops; "pitstopgo": a stop/go penalty of 10 s given first (the menu's
   STOP/GO line then says Yes: the stop serves the penalty alone, sub_560670). */
void race_test_pit_request(int stopgo) {
    float pos[3], yaw = 0;
    if (!g_active || !g_driving || g_pit_state != PIT_NONE) return;
    if (stopgo) give_penalty("Test", PEN_STOP_GO, 10, 0);
    /* The car waits on its box out of the lane's state (the cameras that follow it show the box while the crew comes
       out); race_test_pitstop then enters the lane there. */
    if (track_pit(stall_pit(), pos, &yaw)) {
        phys_place_aiw(pos, yaw, spin_front_z(0));
        phys_halt();
        refresh_pose();
        g_eye_valid = 0;
    }
    g_pit_state = PIT_REQUESTED;
    g_pit_request = g_clock;
    say(lang_tr("Pitstop Requested"));
    hud_pit_event(1);
}

int race_test_pit_line(char *out, size_t cap) {
    float wear[4];
    static const char *const states[5] = {"none", "requested", "approach", "service", "leaving"};
    if (!g_active) return 0;
    phys_tyre_wear(wear, 0);
    snprintf(out, cap, "pittest t=%.1f state=%s fuel=%.2f to=%.2f wear=%.3f %.3f %.3f %.3f mask=%d repair=%d damaged=%d dmgline=%d timer=%.1f release=%.1f "
             "lines=%d tyres_end=%.2f jacks=%.3f %.3f %.3f %.3f desc=%s | msg=%s",
             g_clock, states[g_pit_state < 5 ? g_pit_state : 0], phys_fuel(), g_pit_fuel_to, wear[0], wear[1], wear[2], wear[3],
             g_pit_mask, g_pit_repair, phys_body_damaged(), g_pl[PL_DAMAGE].option, g_pit_state == PIT_SERVICE ? g_clock - g_pit_t0 : 0.0f,
             g_pit_state == PIT_SERVICE ? g_pit_release - g_pit_t0 : 0.0f, g_pit_tire_lines, g_pit_tire_end, g_pit_lift[0], g_pit_lift[1],
             g_pit_lift[2], g_pit_lift[3], g_pit_desc, g_message);
    return 1;
}

static int is_tyre_line(int l) {
    return l >= PL_TIRES && l <= PL_RR;
}

/* [PITMENU] key with the default the HDV comments give. */
static int pitmenu(const char *key, int index, int def) {
    return (int)phys_hdv("PITMENU", key, index, (float)def);
}

static int relative_fuel(void) {
    return settings_value("Relative Fuel Strategy", 0) > 0.5f;
}

static int imperial(void) {
    return settings_value("Measurement Units", 0) > 0.5f;
}

/* Litres of the setup's planned stop n (1..3): PitstopNRange read on the FuelRange scale. */
static float planned_fuel(int n) {
    char key[40];
    PhysSetting *s;
    snprintf(key, sizeof(key), "GENERAL.Pitstop%d", n);
    s = phys_setting_find(key);
    return s ? phys_setting_value(s) : phys_fuel_capacity();
}

static void fuel_option_from(float litres) {
    PitLine *l = &g_pl[PL_FUEL];
    int o = g_fuel_step > 0 ? (int)floorf((litres - g_fuel_min) / g_fuel_step + 0.5f) : 0;
    if (o < 0) o = 0;
    if (o > l->count - 1) o = l->count - 1;
    l->option = o;
}

static float fuel_choice(void) {
    return g_fuel_min + g_fuel_step * (float)g_pl[PL_FUEL].option;
}

/* The wheel whose held compound a tyre line's options follow (sub_55E030): R TIRES and RL TIRE the rear left, FR TIRE
   the front right, RR TIRE the rear right, the other lines the front left. */
static int line_wheel(int l) {
    return l == PL_RTIRES || l == PL_RL ? 2 : l == PL_FR ? 1 : l == PL_RR ? 3 : 0;
}

/* The restricted lists (sub_55E030): CompoundRestrictions' bit 1, or a session whose free settings lack 0x10 (a fixed
   setup or a parc ferme holding, garage_adjust_mask). */
static int tyres_restricted(void) {
    return (pitmenu("CompoundRestrictions", 0, 0) & 1) || !(garage_adjust_mask() & 0x10);
}

/* The compound of option k of tyre line l, -1 for "No Change" (0) and beyond the list (sub_55E030, spec_stands 8.9).
   Restricted: the TBC's compounds in order, a rain one (WetWeather=1) in the test day, the warm-up and the race or once
   the track has been wet in the session (spec_meteo 7.1), a dry one only when it is the compound the line's wheel is
   held to, or when that wheel holds none. Otherwise option k is compound k - 1, every one of them. */
static int pl_compound_of(int l, int k) {
    int n = phys_compound_count(), i, hold, kind;
    if (k <= 0) return -1;
    if (!tyres_restricted()) return k - 1 < n ? k - 1 : -1;
    hold = g_cmp_hold[line_wheel(l)];
    kind = g_session_count ? session()->kind : SES_TEST;
    for (i = 0; i < n; i++) {
        int ok = phys_compound_wet(i) ? kind == SES_TEST || kind == SES_WARMUP || kind == SES_RACE || weather_track_wetted()
                                      : hold < 0 || hold == i;
        if (ok && --k == 0) return i;
    }
    return -1;
}

/* Tyre options (sub_55E890): "No Change" then the compounds pl_compound_of lists. An option beyond a shorter list stays
   until a key moves it; it reads as "No Change". */
static void tyre_counts(void) {
    int l;
    for (l = PL_TIRES; l <= PL_RR; l++) {
        int c = 1;
        while (pl_compound_of(l, c) >= 0) c++;
        g_pl[l].count = c;
    }
}

/* Damage: N/A until the car is hurt, then the repair the damage needs, at most the HDV's Damage (sub_55DF00). */
static void damage_line(void) {
    PitLine *l = &g_pl[PL_DAMAGE];
    int wing, max = pitmenu("Damage", 0, 1), need = 0;
    float susp;
    int wheels = phys_damage_state(&wing, &susp);
    if (phys_body_damaged() || wing) need = 1;
    if (susp > 0 || wheels > 0) need = 2;
    if (need > max) need = max;
    if (need <= 0) {
        l->count = 1;
        l->option = 0;
        return;
    }
    if (l->count != max + 1 || l->option < need) l->option = need;
    l->count = max + 1;
}

/* Stop/go: N/A without one to serve, Yes by default once one is owed (sub_55E700). */
static void stopgo_line(void) {
    PitLine *l = &g_pl[PL_STOPGO];
    int owed = pen_count(PEN_STOP_GO) > 0;
    if (!owed) {
        l->count = 1;
        l->option = 0;
    } else if (l->count != 2) {
        l->count = 2;
        l->option = 0;
    }
}

/* The menu as the setup fills it at the start of a session (sub_55EF40). */
static void menu_reset(void) {
    static const int setup_lines[] = {PL_LFENDER, PL_RFENDER, PL_FWING, PL_RWING, PL_WEDGE, PL_RADIATOR, PL_TRACKBAR};
    static const char *const setup_keys[] = {"BODYAERO.LeftFenderFlare", "BODYAERO.RightFenderFlare", "FRONTWING.FW",
                                             "REARWING.RW", "GENERAL.Wedge", "BODYAERO.Radiator", "SUSPENSION.LeftTrackBar"};
    PhysSetting *front = phys_setting_find("GENERAL.FrontTireCompound");
    PhysSetting *rear = phys_setting_find("GENERAL.RearTireCompound");
    float fmin = phys_hdv("GENERAL", "FuelRange", 0, 1.0f), fstep = phys_hdv("GENERAL", "FuelRange", 1, 1.0f);
    int fcount = (int)phys_hdv("GENERAL", "FuelRange", 2, 100.0f), l, c;
    memset(g_pl, 0, sizeof(g_pl));
    g_pl[PL_STOPGO].visible = pitmenu("StopGo", 0, 1);
    g_pl[PL_FUEL].visible = pitmenu("Fuel", 0, 1);
    g_pl[PL_TIRES].visible = pitmenu("AllTires", 0, 0);
    g_pl[PL_FTIRES].visible = pitmenu("FrontRearTires", 0, 1);
    g_pl[PL_RTIRES].visible = pitmenu("FrontRearTires", 1, 1);
    g_pl[PL_LTIRES].visible = pitmenu("LeftRightTires", 0, 0);
    g_pl[PL_RITIRES].visible = pitmenu("LeftRightTires", 1, 0);
    for (c = 0; c < 4; c++) {
        char key[48];
        g_pl[PL_FL + c].visible = pitmenu("IndividualTires", c, 0);
        snprintf(key, sizeof(key), "%s.Pressure", k_corner_names[c]);
        g_pl[PL_PRESS + c].set = phys_setting_find(key);
        g_pl[PL_PRESS + c].visible = pitmenu("Pressure", c, 0) && g_pl[PL_PRESS + c].set;
        snprintf(key, sizeof(key), "%s.SpringRubber", k_corner_names[c]);
        g_pl[PL_RUBBER + c].set = phys_setting_find(key);
        g_pl[PL_RUBBER + c].visible = pitmenu("SpringRubber", c, 0) && g_pl[PL_RUBBER + c].set;
    }
    for (c = 0; c < (int)(sizeof(setup_lines) / sizeof(setup_lines[0])); c++) {
        static const char *const pm_keys[] = {"FenderFlare", "FenderFlare", "FrontWing", "RearWing", "Wedge", "Radiator", "TrackBar"};
        static const int pm_index[] = {0, 1, 0, 0, 0, 0, 0};
        static const int pm_def[] = {0, 0, 1, 0, 0, 0, 0};
        PitLine *p = &g_pl[setup_lines[c]];
        p->set = phys_setting_find(setup_keys[c]);
        p->visible = pitmenu(pm_keys[c], pm_index[c], pm_def[c]) && p->set;
    }
    g_pl[PL_DRIVER].visible = pitmenu("Driver", 0, 1);
    g_pl[PL_DAMAGE].visible = pitmenu("Damage", 0, 1) > 0;
    /* The car is prepared from its setup again: no value the crew set stands (spec_stands 8.10). */
    phys_pit_clear();
    for (l = 0; l < PL_COUNT; l++) {
        PitLine *p = &g_pl[l];
        p->count = 1;
        p->wrap = l == PL_STOPGO || is_tyre_line(l) || l == PL_DRIVER || l == PL_DAMAGE;
        if (p->set) {
            p->count = p->set->count > 0 ? p->set->count : 1;
            p->option = p->posed = p->set->setting;
        }
    }
    /* The drivers of the car (spec_stands 8.11): one option each, the current one chosen. */
    g_pl[PL_DRIVER].count = g_driver_n > 0 ? g_driver_n : 1;
    g_pl[PL_DRIVER].option = g_pl[PL_DRIVER].posed = g_driver_cur;
    {
        /* What the session lets the crew change (sub_55EF40, the free settings garage_adjust_mask): the fuel without
           its bit 8, the front wing without 0x40, every other setup line once the mask is not whole. */
        int mask = garage_adjust_mask();
        g_pl[PL_FUEL].locked = !(mask & 8);
        g_pl[PL_FWING].locked = !(mask & 0x40);
        if (mask != 0x7FFFFFFF) {
            for (l = PL_LFENDER; l < PL_DAMAGE; l++) {
                if (l != PL_FWING && l != PL_DRIVER) g_pl[l].locked = 1;
            }
        }
    }
    /* Fuel: the FuelRange steps, from 0 when the menu gives the litres to add. */
    g_fuel_min = relative_fuel() ? 0.0f : fmin;
    g_fuel_step = fstep > 0 ? fstep : 1.0f;
    g_pl[PL_FUEL].count = fcount + (relative_fuel() && fstep > 0 ? (int)(fmin / fstep) : 0);
    if (g_pl[PL_FUEL].count < 1) g_pl[PL_FUEL].count = 1;
    fuel_option_from(planned_fuel(1));
    if (g_session_count && (session()->kind == SES_QUALIFY || session()->kind == SES_WARMUP || session()->kind == SES_RACE)) {
        /* The compound each wheel is held to (sub_55EF40): the first menu of a qualifying, warm-up or race holds a wheel
           without one to the setup's compound when it is a dry one, the front one for the front wheels (all of them with
           CompoundRestrictions' bit 2), the rear one for the others. */
        int c;
        for (c = 0; c < 4; c++) {
            const PhysSetting *s = c < 2 || (pitmenu("CompoundRestrictions", 0, 0) & 2) ? front : rear;
            int k = s ? s->setting : 0;
            if (g_cmp_hold[c] < 0 && k >= 0 && k < phys_compound_count() && !phys_compound_wet(k)) g_cmp_hold[c] = k;
        }
    }
    /* Tyres: each line on the option of the setup's compound (the front one for F TIRES, the rear one for the others,
       as the game fills them), option 1 when its list has none; a line the HDV does not offer on "No Change". */
    tyre_counts();
    for (l = PL_TIRES; l <= PL_RR; l++) {
        PhysSetting *s = l == PL_FTIRES ? front : rear;
        int k;
        g_pl[l].option = 1;
        for (k = 1; k < g_pl[l].count; k++) {
            if (pl_compound_of(l, k) == (s ? s->setting : 0)) {
                g_pl[l].option = k;
                break;
            }
        }
        if (!g_pl[l].visible) g_pl[l].option = 0;
    }
    stopgo_line();
    damage_line();
    g_pl_sel = PL_FUEL;
    g_stops_done = 0;
}

/* Up / Down: the next selectable line, wrapping, skipping the hidden and single-option ones; FUEL if none. */
static int pl_selectable(int l) {
    return g_pl[l].visible && g_pl[l].count > 1;
}

static void pl_move(int dir) {
    int k, l = g_pl_sel;
    for (k = 0; k < 2 * PL_COUNT; k++) {
        l = (l + dir + PL_COUNT) % PL_COUNT;
        if (pl_selectable(l)) {
            g_pl_sel = l;
            return;
        }
    }
    g_pl_sel = PL_FUEL;
}

void race_pit_key(int up, int down, int inc, int dec) {
    PitLine *l;
    if (!g_active || !(up || down || inc || dec)) return;
    g_pl_key_t = g_clock;
    stopgo_line();
    damage_line();
    /* One key per frame: Up, then Down, then Inc, then Dec. */
    if (up) {
        pl_move(-1);
        return;
    }
    if (down) {
        pl_move(1);
        return;
    }
    if (!pl_selectable(g_pl_sel)) return;
    l = &g_pl[g_pl_sel];
    if (is_tyre_line(g_pl_sel)) tyre_counts();
    /* A line the session's free settings hold does not move (sub_55F570, sub_55F5D0). */
    if (l->locked) return;
    l->option += inc ? 1 : -1;
    if (l->wrap) l->option = (l->option + l->count) % l->count;
    else if (l->option < 0) l->option = 0;
    else if (l->option > l->count - 1) l->option = l->count - 1;
}

static void pl_label(int l, char *out, size_t cap) {
    static const char *const fixed[PL_COUNT] = {
        "STOP/GO:", "FUEL:", "TIRES:", "F TIRES:", "R TIRES:", "LF TIRES:", "RT TIRES:", "FL TIRE:", "FR TIRE:", "RL TIRE:",
        "RR TIRE:", 0, 0, 0, 0, "DRIVER:", "WEDGE:", 0, "TRACK BAR:", "FL PRESS:", "FR PRESS:", "RL PRESS:", "RR PRESS:",
        "FL RUBBER:", "FR RUBBER:", "RL RUBBER:", "RR RUBBER:", "DAMAGE:"};
    int flags = (int)phys_hdv("GENERAL", "GarageDisplayFlags", 0, 0);
    if (fixed[l]) {
        str_copy(out, cap, fixed[l]);
    } else if (l == PL_LFENDER || l == PL_RFENDER) {
        snprintf(out, cap, "%c %s", l == PL_LFENDER ? 'L' : 'R', (flags & 0x80) ? "FLIP UP:" : "FENDER:");
    } else if (l == PL_FWING) {
        int f = flags & 0x18;
        str_copy(out, cap, f == 8 ? "F WING:" : f == 16 ? "F SPLITTER:" : f == 24 ? "F AIR DAM:" : "FRONT DF:");
    } else if (l == PL_RWING) {
        int f = flags & 0x60;
        str_copy(out, cap, f == 0x20 ? "R WING:" : f == 0x40 ? "R SPOILER:" : "REAR DF:");
    } else {
        str_copy(out, cap, (flags & 2) ? "RADIATOR:" : "GRILLE:");
    }
    /* The label through the dictionary (sub_55DA90, translated where the menu is drawn). */
    str_copy(out, cap, lang_tr(out));
}

/* A setup line's value at option o: the range's base + step x o, in double as the game keeps its ranges. */
static double pl_val(const PitLine *p, int o) {
    return p->set ? p->set->dbase + p->set->dstep * (double)o : 0.0;
}

/* The game's rounding to an integer (sub_481B70: to the nearest). */
static int pl_round(double v) {
    return (int)floor(v + 0.5);
}

/* The game's way of showing a value against the one on the car (sub_55F620): v alone at the posed option, else
   "v (-d)" below it and "v (+d)" above it (by the options), d = posed - v or v - posed, in the format given; with
   whole numbers (round) both are rounded apart. */
static void pl_fmt(char *out, size_t cap, const char *fmt, int round, double v, double vp, int o, int op) {
    char a[32], d[32];
    double diff = o < op ? vp - v : v - vp;
    if (round) {
        snprintf(a, sizeof(a), fmt, pl_round(v));
        snprintf(d, sizeof(d), fmt, pl_round(diff));
    } else {
        snprintf(a, sizeof(a), fmt, v);
        snprintf(d, sizeof(d), fmt, diff);
    }
    if (o == op) snprintf(out, cap, "%s", a);
    else snprintf(out, cap, "%s (%c%s)", a, o < op ? '-' : '+', d);
}

static void pl_value(int l, char *out, size_t cap) {
    const PitLine *p = &g_pl[l];
    int flags = (int)phys_hdv("GENERAL", "GarageDisplayFlags", 0, 0), same = p->option == p->posed;
    if (l == PL_STOPGO) {
        int left = 0, k;
        for (k = 0; k < g_pen_n; k++) {
            if (g_pen[k].type == PEN_STOP_GO) {
                left = g_pen[k].laps;
                break;
            }
        }
        /* "N/A", "Yes" / "No", "Lap" / "Laps" through the dictionary (sub_55F620). */
        if (p->count < 2) str_copy(out, cap, lang_tr("N/A"));
        else snprintf(out, cap, "%s (%d %s)", lang_tr(p->option == 0 ? "Yes" : "No"), left, lang_tr(left == 1 ? "Lap" : "Laps"));
    } else if (l == PL_FUEL) {
        float v = fuel_choice(), k = ai_player_fuel_k();
        char laps[16] = "";
        if (k > 0) snprintf(laps, sizeof(laps), "/%d", (int)(v * k));
        if (imperial()) snprintf(out, cap, "%s%4.1f%s", relative_fuel() ? "+" : "", v * 0.264172f, laps);
        else snprintf(out, cap, "%s%d%s", relative_fuel() ? "+" : "", (int)floorf(v + 0.5f), laps);
    } else if (is_tyre_line(l)) {
        int k = pl_compound_of(l, p->option);
        str_copy(out, cap, k < 0 ? lang_tr("No Change") : lang_compound(phys_compound_name(k)));
    } else if (l == PL_DRIVER) {
        /* The chosen driver's name, 11 characters at most ("%.11s"). */
        snprintf(out, cap, "%.11s", g_driver_name[p->option >= 0 && p->option < 4 ? p->option : 0]);
    } else if (l == PL_DAMAGE) {
        static const char *const repair[3] = {"Do Not Repair", "Repair Body", "Repair All"};
        str_copy(out, cap, lang_tr(p->count < 2 ? "N/A" : repair[p->option < 0 ? 0 : p->option > 2 ? 2 : p->option]));
    } else if (!p->set) {
        out[0] = 0;
    } else if (l == PL_LFENDER || l == PL_RFENDER || l == PL_TRACKBAR) {
        /* Fender flares (the step + 1 with GarageDisplayFlags' bit 0x80) and the track bar: the value in cm, or inches. */
        if (l != PL_TRACKBAR && (flags & 0x80)) pl_fmt(out, cap, "%d", 1, p->option + 1, p->posed + 1, p->option, p->posed);
        else if (imperial()) pl_fmt(out, cap, "%.2f", 0, pl_val(p, p->option) * 100.0 * 0.3937007874015748, pl_val(p, p->posed) * 100.0 * 0.3937007874015748, p->option, p->posed);
        else pl_fmt(out, cap, "%.1f", 0, pl_val(p, p->option) * 100.0, pl_val(p, p->posed) * 100.0, p->option, p->posed);
    } else if (l == PL_FWING) {
        pl_fmt(out, cap, "%d", 1, p->option + 1, p->posed + 1, p->option, p->posed);
    } else if (l == PL_RWING) {
        /* The step + 1 with GarageDisplayFlags' bit 1, else the value rounded; the difference "(%d)" below, "(+%d)" above. */
        int v = (flags & 1) ? p->option + 1 : pl_round(pl_val(p, p->option));
        int d = (flags & 1) ? p->option - p->posed : pl_round(pl_val(p, p->option) - pl_val(p, p->posed));
        if (same) snprintf(out, cap, "%d", v);
        else if (p->option < p->posed) snprintf(out, cap, "%d (%d)", v, d);
        else snprintf(out, cap, "%d (+%d)", v, d);
    } else if (l == PL_WEDGE) {
        snprintf(out, cap, "%.2f %s", pl_val(p, p->option), lang_tr("turns"));
    } else if (l == PL_RADIATOR) {
        /* N/A with one option, the step + 1 with GarageDisplayFlags' bit 2, else 100 - the value, in %. */
        if (p->count == 1) {
            str_copy(out, cap, lang_tr("N/A"));
        } else if (flags & 2) {
            pl_fmt(out, cap, "%d", 1, p->option + 1, p->posed + 1, p->option, p->posed);
        } else {
            double v = 100.0 - pl_val(p, p->option), vp = 100.0 - pl_val(p, p->posed);
            if (same) snprintf(out, cap, "%d%%", pl_round(v));
            else if (p->option < p->posed) snprintf(out, cap, "%d%% (-%d%%)", pl_round(v), pl_round(vp - v));
            else snprintf(out, cap, "%d%% (+%d%%)", pl_round(v), pl_round(v - vp));
        }
    } else if (l >= PL_PRESS && l < PL_PRESS + 4) {
        if (imperial()) pl_fmt(out, cap, "%.1f", 0, pl_val(p, p->option) * 0.1450377377387031, pl_val(p, p->posed) * 0.1450377377387031, p->option, p->posed);
        else pl_fmt(out, cap, "%d", 1, pl_val(p, p->option), pl_val(p, p->posed), p->option, p->posed);
    } else if (l >= PL_RUBBER && l < PL_RUBBER + 4) {
        /* 0 at the first step (detached), else the value x 0.001, x 5.710147 more in imperial units; rounded. */
        double m = imperial() ? 5.710147155067049 : 1.0;
        double v = p->option ? pl_val(p, p->option) * 0.001 * m : 0.0, vp = p->posed ? pl_val(p, p->posed) * 0.001 * m : 0.0;
        pl_fmt(out, cap, "%d", 1, v, vp, p->option, p->posed);
    } else {
        out[0] = 0;
    }
}

/* Test word "tyrelist" (port tool): the pit menu's tyre options of the player's car (the all-tyres line), "No Change"
   and each compound it lists now, as the menu writes them. */
int race_test_pit_tyres(char *out, size_t cap) {
    PitLine *p = &g_pl[PL_TIRES];
    int keep = p->option, o;
    size_t at = 0;
    out[0] = 0;
    if (!g_active) return 0;
    tyre_counts();
    for (o = 0; o < p->count && at < cap; o++) {
        char txt[64];
        p->option = o;
        pl_value(PL_TIRES, txt, sizeof(txt));
        at += (size_t)snprintf(out + at, cap - at, "%s%d %s", o ? ", " : "", o, txt);
    }
    p->option = keep;
    return 1;
}

int race_pit_lines(RacePitLine *out, int cap, int *selected) {
    int l, n = 0;
    if (selected) *selected = -1;
    if (!g_active || !out) return 0;
    stopgo_line();
    damage_line();
    /* A selected line that lost its options gives the selection to the previous selectable one. */
    if (!pl_selectable(g_pl_sel)) pl_move(-1);
    for (l = 0; l < PL_COUNT && n < cap; l++) {
        if (!g_pl[l].visible) continue;
        pl_label(l, out[n].label, sizeof(out[n].label));
        pl_value(l, out[n].value, sizeof(out[n].value));
        out[n].selectable = pl_selectable(l);
        if (l == g_pl_sel && selected) *selected = n;
        n++;
    }
    return n;
}

/* The planned stops of the setup's strategy for the PIT: line (spec_hud 7.3): each stint is the laps its fuel lasts
   less Race Stint Offset. */
static int next_pit_lap(void) {
    PhysSetting *ns = phys_setting_find("GENERAL.NumPitstops");
    PhysSetting *fs = phys_setting_find("GENERAL.Fuel");
    int n = ns ? (int)phys_setting_value(ns) : 0, i, lap;
    float k = ai_player_fuel_k(), off = settings_value("Race Stint Offset", 0);
    if (n <= 0 || g_stops_done >= n) return 0;
    if (!(k > 0)) return 1024 * (g_stops_done + 1);
    lap = (int)((fs ? phys_setting_value(fs) : phys_fuel()) * k) - (int)off;
    for (i = 1; i <= g_stops_done; i++) lap += (int)(planned_fuel(i) * k) - (int)off;
    return lap;
}

/* The service's sum and description (sub_560670, for every car; shown for the player's car whoever drives it): an
   item of time t with its concurrent share c adds (1 - c) t to the sequential part, named in the description when it
   is 1 s or more, and is the concurrent part's candidate c t. */
typedef struct PitSum {
    float seq, conc, conc_t;
    const char *conc_label;
} PitSum;

static void pit_item(PitSum *s, const char *label, float t, float c) {
    char part[96];
    s->seq += t * (1.0f - c);
    if (t * (1.0f - c) >= 1.0f) {
        snprintf(part, sizeof(part), "%s%s %.0f %s", g_pit_desc[0] ? ", " : "", lang_tr(label), t * (1.0f - c), lang_tr("sec"));
        strncat(g_pit_desc, part, sizeof(g_pit_desc) - strlen(g_pit_desc) - 1);
    }
    if (t * c > s->conc) {
        s->conc = t * c;
        s->conc_t = t;
        s->conc_label = label;
    }
}

/* At 53 bits, as the game's world pass runs them (sub_4625A0's tree; spec_multicorps 23): the pit object's service
   (sub_560670, sub_563220, sub_563750). Evaluated so on the PC (simeval.h, PORT_AI_FLOAT_EVAL), until simeval_end.h;
   the rest of this file as the game's frame, at Direct3D's 24 bits (in float). */
#include "simeval.h"
/* The tyres' item: its concurrent candidate is 1 s + its share of B_p (sub_560670). */
static void pit_tyre_item(PitSum *s, float bp, float share) {
    pit_item(s, "TIRES:", bp, share);
    if (1.0f + share * bp > s->conc) {
        s->conc = 1.0f + share * bp;
        s->conc_t = bp;
        s->conc_label = "TIRES:";
    }
}

/* The longest concurrent job closes the description when it is not named in it yet. */
static void pit_desc_close(const PitSum *s) {
    char part[96];
    if (s->conc_t > 0 && s->conc_label && s->conc_label[0] && !strstr(g_pit_desc, lang_tr(s->conc_label))) {
        /* The labels and "sec" through the dictionary (sub_560670). */
        snprintf(part, sizeof(part), "%s%s %.0f %s", g_pit_desc[0] ? ", " : "", lang_tr(s->conc_label), s->conc_t, lang_tr("sec"));
        strncat(g_pit_desc, part, sizeof(g_pit_desc) - strlen(g_pit_desc) - 1);
    }
}

/* Pit stop duration from the HDV's crew times (sub_560670): sequential parts add up, concurrent parts overlap; the
   description lists them for "Pitstop Description". */
static float service_time(int stopgo_only) {
    float t, prep;
    PitSum sum = {0, 0, 0, ""};
    int i, n = 0, l, mask = 0;
    g_pit_desc[0] = 0;
#define PIT_ITEM(label, time, share) pit_item(&sum, (label), (time), (share))
    /* Preparation: late crews add (request + Preparation[1] - now) x Preparation[2], at most Preparation[3], among
       the concurrent jobs. */
    prep = sim_fmaxf(0.0f, sim_fminf((g_pit_request + phys_hdv("PITMENU", "Preparation", 1, 25.0f) - g_clock) *
                                 phys_hdv("PITMENU", "Preparation", 2, 0.5f),
                             phys_hdv("PITMENU", "Preparation", 3, 4.5f)));
    g_pit_fuel_from = phys_fuel();
    g_pit_fuel_to = relative_fuel() ? sim_fminf(phys_fuel_capacity(), sim_fmaxf(1.0f, g_pit_fuel_from + fuel_choice())) : fuel_choice();
    g_pit_mask = 0;
    g_pit_repair = 0;
    g_pit_repaired = 0;
    if (stopgo_only) return 0;
    if (g_pit_fuel_to < g_pit_fuel_from) {
        /* A target below the tank: nothing taken out in a qualifying or a race (the message), elsewhere the tank set
           to it at once, without time (sub_560670). A target above it flows in, in every session (below). Until
           22 November 2026 the port set the tank at once outside a qualifying and a race even to add fuel, without its
           time: the real game fills it at FuelTime[0] L/s there too (recording 032, a practice). */
        if (race_session_is_race() || session()->kind == SES_QUALIFY) {
            if (g_pit_fuel_to < g_pit_fuel_from - 0.05f) say(lang_tr("Fuel cannot be removed during qualifying or race"));
            g_pit_fuel_to = g_pit_fuel_from;
        } else {
            phys_set_fuel(g_pit_fuel_to);
            g_pit_fuel_from = g_pit_fuel_to;
        }
    }
    g_pit_fuel_rate = phys_hdv("PITMENU", "FuelTime", 0, 12.0f);
    if (g_pit_fuel_rate <= 0) g_pit_fuel_rate = 12.0f;
    g_pit_fuel_t0 = g_clock + prep + phys_hdv("PITMENU", "FuelTime", 2, 1.0f) + phys_hdv("PITMENU", "FuelTime", 1, 2.0f) * frand();
    if (fabsf(g_pit_fuel_to - g_pit_fuel_from) > 0.05f) {
        t = fabsf(g_pit_fuel_to - g_pit_fuel_from) / g_pit_fuel_rate + phys_hdv("PITMENU", "FuelTime", 2, 1.0f) +
            phys_hdv("PITMENU", "FuelTime", 3, 0.5f) + phys_hdv("PITMENU", "FuelTime", 1, 2.0f) * frand();
        PIT_ITEM("FUEL:", t, phys_hdv("PITMENU", "FuelTime", 4, 1.0f));
    }
    if (settings_value("Smart Pitcrew", 1) > 0.5f) {
        /* Smart Pitcrew (sub_560670): a damaged tyre (sub_596070) no line changes puts the most precise offered line over
           its wheel, when on "No Change", on the option of the compound the wheel runs on: the menu itself changes. */
        static const int best[4][4] = {{PL_FL, PL_FTIRES, PL_LTIRES, PL_TIRES},
                                       {PL_FR, PL_FTIRES, PL_RITIRES, PL_TIRES},
                                       {PL_RL, PL_RTIRES, PL_LTIRES, PL_TIRES},
                                       {PL_RR, PL_RTIRES, PL_RITIRES, PL_TIRES}};
        for (i = 0; i < 4; i++) {
            int w = 0, k, line = -1;
            for (l = PL_TIRES; l <= PL_RR; l++) {
                if (g_pl[l].option != 0 && (k_pl_wheels[l] >> i) & 1) w = 1;
            }
            if (w || !phys_tyre_damaged(i)) continue;
            for (k = 0; k < 4 && line < 0; k++) {
                if (g_pl[best[i][k]].visible) line = best[i][k];
            }
            if (line < 0 || g_pl[line].option != 0) continue;
            for (k = 1; k < g_pl[line].count; k++) {
                if (pl_compound_of(line, k) == phys_wheel_compound(i)) {
                    g_pl[line].option = k;
                    break;
                }
            }
        }
    }
    /* Tyres: the wheels of every line on a compound (the times count them even where DamagedTiresOnly leaves a tyre on):
       the longest of their draws plus TireTime[0] for two wheels at most, else TireTime[1]; its concurrent part comes 1 s
       later (sub_560670). */
    for (l = PL_TIRES; l <= PL_RR; l++) {
        if (g_pl[l].option != 0) mask |= k_pl_wheels[l];
    }
    for (i = 0; i < 4; i++) n += (mask >> i) & 1;
    {
        float extra = 0, bp = 0;
        for (i = 0; i < 4; i++) {
            if ((mask >> i) & 1) {
                float k = sim_asinf(2.0f * frand() - 1.0f) / 3.14159265f + 0.5f;
                extra = sim_fmaxf(extra, phys_hdv("PITMENU", "TireTime", 2, 2.0f) * k * k * k * k);
            }
        }
        if (n) {
            float share = phys_hdv("PITMENU", "TireTime", 3, 1.0f);
            bp = extra + phys_hdv("PITMENU", "TireTime", n <= 2 ? 0 : 1, 5.5f);
            /* Sequential (1 - share) B_p; concurrent 1 + share B_p (+ the preparation, below). */
            pit_tyre_item(&sum, bp, share);
        }
        /* The jacks (sub_563220): from the service's start to the tyres' end, the preparation included (+0x2204). */
        g_pit_jacks_end = g_clock + bp + prep;
        g_pit_tire_end = bp + prep;
    }
    /* Each line's compound on its wheels (sub_5A0870), a new tyre at the pressure of the wheel's PRESS line
       (sub_596010); with DamagedTiresOnly only on a damaged tyre. The line's jacks are called (sub_563220). */
    g_pit_mask = 0;
    g_pit_jack_lines = 0;
    g_pit_tire_lines = 0;
    for (l = PL_TIRES; l <= PL_RR; l++) {
        int cmp = pl_compound_of(l, g_pl[l].option), w;
        if (cmp < 0) continue;
        g_pit_jack_lines |= 1 << l;
        g_pit_tire_lines = g_pit_jack_lines >> PL_TIRES;
        for (w = 0; w < 4; w++) {
            if (!((k_pl_wheels[l] >> w) & 1)) continue;
            if (pitmenu("DamagedTiresOnly", 0, 0) && !phys_tyre_damaged(w)) continue;
            g_pit_mask |= 1 << w;
            phys_pit_tyre(w, cmp);
            if (g_pl[PL_PRESS + w].set) phys_pit_value(g_pl[PL_PRESS + w].set, g_pl[PL_PRESS + w].option);
        }
    }
    {
        /* The setup lines whose option is not the car's (sub_595FE0): the value set on the car, the line's option posed;
           each a concurrent job of its time (the fender flares FenderFlareTime, the wings FrontWingTime and
           RearWingTime, the wedge, the radiator, the track bar). */
        static const struct {
            int line;
            const char *key;
            float def;
        } jobs[] = {{PL_LFENDER, "FenderFlareTime", 3.5f}, {PL_RFENDER, "FenderFlareTime", 3.5f}, {PL_FWING, "FrontWingTime", 8.0f},
                    {PL_RWING, "RearWingTime", 8.0f},       {PL_WEDGE, "WedgeTime", 3.5f},         {PL_RADIATOR, "RadiatorTime", 5.0f},
                    {PL_TRACKBAR, "TrackBarTime", 3.5f}};
        char label[24];
        int changed = g_pit_mask != 0;
        for (i = 0; i < (int)(sizeof(jobs) / sizeof(jobs[0])); i++) {
            PitLine *p = &g_pl[jobs[i].line];
            if (!p->set || p->option == p->posed) continue;
            pl_label(jobs[i].line, label, sizeof(label));
            PIT_ITEM(label, phys_hdv("PITMENU", jobs[i].key, 0, jobs[i].def), 1.0f);
            p->posed = p->option;
            phys_pit_value(p->set, p->option);
            changed = 1;
        }
        /* Pressures alone with PressureOnTheFly (sub_596010 kind 1), the spring rubbers (kind 5). */
        for (i = 0; i < 4; i++) {
            PitLine *p = &g_pl[PL_PRESS + i];
            if (!pitmenu("PressureOnTheFly", 0, 0) || !p->set || p->option == p->posed) continue;
            p->posed = p->option;
            phys_pit_value(p->set, p->option);
            pl_label(PL_PRESS + i, label, sizeof(label));
            PIT_ITEM(label, phys_hdv("PITMENU", "PressureTime", 0, 2.5f), 1.0f);
            changed = 1;
        }
        for (i = 0; i < 4; i++) {
            PitLine *p = &g_pl[PL_RUBBER + i];
            if (!p->set || p->option == p->posed) continue;
            p->posed = p->option;
            phys_pit_value(p->set, p->option);
            pl_label(PL_RUBBER + i, label, sizeof(label));
            PIT_ITEM(label, phys_hdv("PITMENU", "SpringRubberTime", 0, 3.0f), 1.0f);
            changed = 1;
        }
        if (changed) {
            /* The car with the crew's values (the garage's setup is left as it is), then the new tyres. */
            phys_pit_apply();
            if (g_pit_mask) phys_new_tyres(g_pit_mask);
        }
    }
    if (g_pl[PL_DRIVER].option != g_pl[PL_DRIVER].posed) {
        /* The driver (sub_560670): DriverTime[0] + a draw x DriverTime[1] + x DriverTime[2] (x the game's sub_5949E0 of
           the body's points, kept in [0, 1]: 0 here, spec_stands 8.13), concurrent DriverTime[3]; then the change
           (sub_47F770) and the switch between the player and the AI by the new driver's bit of AI Controls Driver. On
           the network a driver of the car riding it (sub_528670's test) takes it at the stop's end instead: no change
           here (spec_multijoueur 6.2); on a client, and on a player's server once its host's car has riders (step 5's
           rest: the game's host is a node as the others). */
        int bits = (int)settings_value("AI Controls Driver", 2.0f), bit;
        t = phys_hdv("PITMENU", "DriverTime", 0, 11.0f) + frand() * phys_hdv("PITMENU", "DriverTime", 1, 1.5f);
        PIT_ITEM("DRIVER:", t, phys_hdv("PITMENU", "DriverTime", 3, 1.0f));
        g_pl[PL_DRIVER].posed = g_pl[PL_DRIVER].option;
        if (g_net_mode && g_net_drivers && g_pl[PL_DRIVER].option > 0 && g_pl[PL_DRIVER].option < g_driver_n) {
            g_net_pit_driver = g_pl[PL_DRIVER].option;
        } else {
            driver_change(g_pl[PL_DRIVER].option);
            bit = (bits >> g_driver_cur) & 1;
            if (bit != pl_ai()) g_driver_switch = 1;
        }
    }
    {
        int wing;
        float susp;
        PitLine *p = &g_pl[PL_DAMAGE];
        phys_damage_state(&wing, &susp);
        if (p->visible && p->count > 1 && p->option > 0) {
            t = phys_hdv("PITMENU", "DamageTime", 0, 8.5f);
            if (wing) t = sim_fmaxf(t, sim_fmaxf(phys_hdv("PITMENU", "FrontWingTime", 1, 8.0f), phys_hdv("PITMENU", "RearWingTime", 1, 33.0f)));
            if (p->option == 2) t = sim_fmaxf(t, phys_hdv("PITMENU", "DamageTime", 2, 90.0f) * susp);
            t += phys_hdv("PITMENU", "DamageTime", 1, 1.0f) * frand();
            PIT_ITEM("DAMAGE:", t, phys_hdv("PITMENU", "DamageTime", 3, 1.0f));
            g_pit_repair = p->option;
        }
    }
#undef PIT_ITEM
    /* The preparation runs alongside the concurrent jobs; the longest of them closes the description. */
    sum.conc += prep;
    pit_desc_close(&sum);
    return sum.seq + sum.conc;
}

/* The description of the AI's service of the player's car (sub_560670 for a car of the AI's type: no preparation),
   from the AI's times of its fuel, tyres and repair. */
static void pit_desc_ai(const AiPlayerStop *s) {
    PitSum sum = {0, 0, 0, ""};
    g_pit_desc[0] = 0;
    if (s->be > 0) pit_item(&sum, "FUEL:", s->be, s->fuel_conc);
    if (s->bp > 0) pit_tyre_item(&sum, s->bp, s->tire_conc);
    if (s->bd > 0) pit_item(&sum, "DAMAGE:", s->bd, s->dmg_conc);
    pit_desc_close(&sum);
}

static void closed_pit_served(void);

/* The jacks' lifts at a time of the service (sub_563220, spec_ia_suspension 6, spec_stands 8.8): with T its start,
   A = TireTime[0], B = TireTime[1], each lift from 0 to 0.096 m in 0.6 s: the front pair (TIRES or F TIRES applied) from
   T + 0.2, down at T + A; the rear pair (TIRES or R TIRES) from T + B + 1 - A, down at T + B; the left side (LF TIRES,
   FL or RL TIRE) from T + B + 0.6 - A, down at T + B; the right side (RT TIRES, FR or RR TIRE) from T + 0.6, down at
   T + A; nothing once the jacks' time is over. Points 0-3: front left, front right, rear left, rear right. */
static void pit_jacks_law(float t, float lift[4]) {
    float a = phys_hdv("PITMENU", "TireTime", 0, 5.5f), b = phys_hdv("PITMENU", "TireTime", 1, 5.5f), h = 0.096f;
    int f = g_pit_jack_lines;
#define JACK_RAMP(from, to) (t < (to) ? h * sim_fminf(1.0f, sim_fmaxf(0.0f, (t - (from)) / 0.6f)) : 0.0f)
    lift[0] = lift[1] = lift[2] = lift[3] = 0;
    if (g_pit_t0 + t >= g_pit_jacks_end) return;
    if (f & ((1 << PL_TIRES) | (1 << PL_FTIRES))) lift[0] = lift[1] = JACK_RAMP(0.2f, a);
    if (f & ((1 << PL_TIRES) | (1 << PL_RTIRES))) lift[2] = lift[3] = JACK_RAMP(b + 1.0f - a, b);
    if (f & ((1 << PL_LTIRES) | (1 << PL_FL) | (1 << PL_RL))) lift[0] = lift[2] = JACK_RAMP(b + 0.6f - a, b);
    if (f & ((1 << PL_RITIRES) | (1 << PL_FR) | (1 << PL_RR))) lift[1] = lift[3] = JACK_RAMP(0.6f, a);
#undef JACK_RAMP
}

/* ~Pit Crew Sets The Minimum Stop (port.h, crew_min_stop): each wheel's jacks held up until its crew's man is done (0:
   the law's), the law's own drop then and whether the law lifts it (only such a wheel is held up). */
static float g_pit_hold[4], g_pit_down0[4];
static int g_pit_lifted[4];

static void pit_jacks(float t, float lift[4]) {
    int w;
    pit_jacks_law(t, lift);
    for (w = 0; w < 4; w++) {
        if (g_pit_hold[w] > 0 && g_pit_lifted[w] && g_pit_t0 + t >= g_pit_down0[w] && g_pit_t0 + t < g_pit_hold[w]) lift[w] = 0.096f;
    }
}

/* The player's service's lifted windows as pit_jacks' law lifts the wheels (sub_563220): each wheel up once its lifts
   are full, down when the first of them drops, none after the jacks' time; a tyre changed that the law never lifts (one
   left tyre asked): the tyres' part as its window (lifted 0). A tyre not changed: up = down = 0. */
static void pit_windows(float out_up[4], float out_down[4], int lifted[4]) {
    float a = phys_hdv("PITMENU", "TireTime", 0, 5.5f), b = phys_hdv("PITMENU", "TireTime", 1, 5.5f), T = g_pit_t0;
    int f = g_pit_jack_lines, w;
    float up[4] = {1e9f, 1e9f, 1e9f, 1e9f}, dn[4] = {-1e9f, -1e9f, -1e9f, -1e9f};
#define CREW_LIFT(mask, u, d)                                   \
    do {                                                        \
        int w_;                                                 \
        for (w_ = 0; w_ < 4; w_++) {                            \
            if (!(((mask) >> w_) & 1)) continue;                \
            up[w_] = sim_fminf(up[w_], (u));                    \
            dn[w_] = sim_fmaxf(dn[w_], (d));                    \
        }                                                       \
    } while (0)
    if (f & ((1 << PL_TIRES) | (1 << PL_FTIRES))) CREW_LIFT(3, T + 0.8f, T + a);
    if (f & ((1 << PL_TIRES) | (1 << PL_RTIRES))) CREW_LIFT(12, T + b + 1.6f - a, T + b);
    if (f & ((1 << PL_LTIRES) | (1 << PL_FL) | (1 << PL_RL))) CREW_LIFT(5, T + b + 1.2f - a, T + b);
    if (f & ((1 << PL_RITIRES) | (1 << PL_FR) | (1 << PL_RR))) CREW_LIFT(10, T + 1.2f, T + a);
#undef CREW_LIFT
    for (w = 0; w < 4; w++) {
        out_up[w] = out_down[w] = 0;
        lifted[w] = 0;
        if (!((g_pit_mask >> w) & 1)) continue;
        if (!(dn[w] > up[w])) {
            up[w] = T + 0.8f;
            dn[w] = T + g_pit_tire_end;
        } else {
            lifted[w] = 1;
        }
        out_up[w] = up[w];
        out_down[w] = sim_fminf(dn[w], g_pit_jacks_end);
        if (!(out_down[w] > out_up[w])) lifted[w] = 0;
    }
}

/* The stall's garage on the car's left (the animated crew mirrored): the garage's spot across the stall's x axis. */
static int garage_left_of(const float spos[3], float syaw, const float g[3]) {
    return (g[0] - spos[0]) * sim_cosf(syaw) + (g[2] - spos[2]) * -sim_sinf(syaw) > 0.0f;
}

static int player_garage_left(void) {
    float spos[3], syaw, g[3], gy;
    if (!track_pit(stall_pit(), spos, &syaw) || !track_garage(stall_pit(), g_spawn_spot >= 0 ? g_spawn_spot : 0, g, &gy)) return 0;
    return garage_left_of(spos, syaw, g);
}

/* ~Pit Crew Stock Cars (port.h): a car's kind for the animated crew from its model's (1 an open-wheeler, 0 a closed car,
   -1 not measured) and its vehicle: a car that is not an open-wheeler whose HDV applies the game's stock car rules
   ([GENERAL] Rules=1, spec_garage_moniteur 3.6: the one key of rFactor that names a stock car) is a stock car (2). ai: AI
   car index, -1 the player's car. */
static int crew_stock_of(int model_kind, int ai) {
    if (model_kind == 1 || !port_on(PORT_PIT_CREW_STOCK_CARS) || ai_vehicle_rules(ai) != 1) return model_kind;
    return 2;
}

/* ~Pit Crew Car Kind (port.h): the car's kind for the animated crew (its set, its pace), -1 with the choice off. */
static int crew_car_kind(int ai) {
    if (!port_on(PORT_PIT_CREW_CAR_KIND)) return -1;
    return crew_stock_of(ai < 0 ? spin_car_kind() : spin_body_car_kind(ai_body(ai)), ai);
}

/* ~Pit Crew Sets The Minimum Stop (port.h, crew.h crew_min_stop): the player's service just timed (pit_update) made to
   wait for the animated crew's gestures: the release, each wheel's jacks, the fuel's flow; a longer game's service keeps
   its own times. Without a crew set, or the choice off, nothing changes (and no journal line). */
static void pit_min_stop(void) {
    CrewStop cs;
    char line[400];
    int w;
    memset(g_pit_hold, 0, sizeof(g_pit_hold));
    memset(g_pit_lifted, 0, sizeof(g_pit_lifted));
    if (!port_on(PORT_PIT_CREW_MIN_STOP) || !crew_active()) return;
    memset(&cs, 0, sizeof(cs));
    cs.kind = crew_car_kind(-1);
    cs.stopgo = g_pit_stopgo && !g_pit_service;
    cs.garage_left = player_garage_left();
    cs.call = g_crew.shown ? g_crew.t_show : -1.0f;
    cs.app = g_crew.shown ? g_crew.t_app : -1.0f;
    cs.t0 = g_pit_t0;
    cs.release = g_pit_release;
    if (g_pit_service) pit_windows(cs.up, cs.down, g_pit_lifted);
    memcpy(g_pit_down0, cs.down, sizeof(g_pit_down0));
    cs.fuel0 = g_pit_fuel_t0;
    cs.fuel1 = g_pit_fuel_t0 - 1.0f;
    if (g_pit_service && g_pit_fuel_to > g_pit_fuel_from + 0.05f && g_pit_fuel_rate > 0)
        cs.fuel1 = g_pit_fuel_t0 + (g_pit_fuel_to - g_pit_fuel_from) / g_pit_fuel_rate;
    if (!crew_min_stop(&cs)) return;
    snprintf(line, sizeof(line), "pitobj: t=%.2f the crew's minimum stop (set %s, its gestures at %.2fx): release %.2f s -> %.2f s, jacks FL %.2f->%.2f "
             "FR %.2f->%.2f RL %.2f->%.2f RR %.2f->%.2f, fuel's flow from %.2f -> %.2f", g_clock, cs.set, cs.pace, g_pit_release - g_pit_t0,
             cs.until - g_pit_t0, cs.down[0] - g_pit_t0, cs.hold[0] - g_pit_t0, cs.down[1] - g_pit_t0, cs.hold[1] - g_pit_t0, cs.down[2] - g_pit_t0,
             cs.hold[2] - g_pit_t0, cs.down[3] - g_pit_t0, cs.hold[3] - g_pit_t0, cs.fuel1 > cs.fuel0 ? cs.fuel0 - g_pit_t0 : -1.0f,
             cs.fuel1 > cs.fuel0 ? cs.fuel_t0 - g_pit_t0 : -1.0f);
    ai_note(line);
    g_pit_release = cs.until;
    if (cs.fuel1 > cs.fuel0) g_pit_fuel_t0 = cs.fuel_t0;
    for (w = 0; w < 4; w++) {
        if (cs.down[w] > cs.up[w] && cs.hold[w] > cs.down[w]) g_pit_hold[w] = cs.hold[w];
    }
}

/* The same for an AI's stop (ai.c begin_stop's hook, AiStopTimes): the player's car under the AI (its own crew), or an AI
   car with ~AI Pit Crews (its crew at its stall, the set of its own kind). */
static void crew_stop_hook(AiStopTimes *t) {
    CrewStop cs;
    char line[400], who[48];
    int w;
    if (!port_on(PORT_PIT_CREW_MIN_STOP) || !crew_active() || (t->index >= 0 && !port_on(PORT_AI_PIT_CREWS))) return;
    memset(&cs, 0, sizeof(cs));
    if (t->index < 0) {
        cs.kind = crew_car_kind(-1);
        cs.garage_left = player_garage_left();
        cs.call = g_crew.shown ? g_crew.t_show : -1.0f;
        cs.app = g_crew.shown ? g_crew.t_app : -1.0f;
    } else {
        cs.kind = crew_car_kind(t->index);
        cs.garage_left = garage_left_of(t->stall, t->stall_yaw, t->home);
        cs.call = t->call;
        cs.app = t->app;
    }
    cs.t0 = t->t0;
    cs.release = t->until;
    memcpy(cs.up, t->up, sizeof(cs.up));
    memcpy(cs.down, t->down, sizeof(cs.down));
    cs.fuel0 = t->flow_t0;
    cs.fuel1 = t->flow_end;
    if (!crew_min_stop(&cs)) return;
    if (t->index < 0) snprintf(who, sizeof(who), "the player's car under the AI");
    else snprintf(who, sizeof(who), "ai%d", t->index);
    snprintf(line, sizeof(line), "%s: t=%.2f %s: the crew's minimum stop (set %s, its gestures at %.2fx): release %.2f s -> %.2f s, jacks FL %.2f->%.2f "
             "FR %.2f->%.2f RL %.2f->%.2f RR %.2f->%.2f, fuel's flow from %.2f -> %.2f", t->index < 0 ? "pitobj" : "aicrew", g_clock,
             who, cs.set, cs.pace, t->until - t->t0, cs.until - t->t0,
             cs.down[0] - t->t0, cs.hold[0] - t->t0, cs.down[1] - t->t0, cs.hold[1] - t->t0, cs.down[2] - t->t0, cs.hold[2] - t->t0,
             cs.down[3] - t->t0, cs.hold[3] - t->t0, cs.fuel1 > cs.fuel0 ? cs.fuel0 - t->t0 : -1.0f, cs.fuel1 > cs.fuel0 ? cs.fuel_t0 - t->t0 : -1.0f);
    ai_note(line);
    t->until = cs.until;
    t->flow_t0 = cs.fuel_t0;
    for (w = 0; w < 4; w++) t->hold[w] = cs.hold[w];
}

/* The service's repair on the player's car (the full model, its drawing, the replay's message), once. */
static void service_repair(void) {
    float susp;
    int wing;
    if (!g_pit_repair || g_pit_repaired) return;
    g_pit_repaired = 1;
    /* The game's message of the repair (sub_560670: class 5, sub-type 1 for the full one), which its replay keeps. */
    if (rp_rec_live() && rp_rec_slot(0) >= 0) replay_repair(g_clock, rp_rec_slot(0), g_pit_repair == 2);
    phys_repair_body(g_pit_repair == 2);
    if (!phys_damage_state(&wing, &susp)) spin_car_repair();
    /* The repair's record (sub_491C60 cases 0 and 1 -> sub_58FDC0): the dents are only brought down to 1. */
    {
        int z;
        for (z = 0; z < 8; z++) g_zone_dent[z] = g_zone_dent[z] > 1 ? 1 : g_zone_dent[z];
    }
    g_wing_gone[0] = g_wing_gone[1] = 0;
}

/* The end of the player's service (sub_563220). A service the AI took over (g_pit_kept): the AI's car is the live one,
   its jacks and its tank are ai.c's (the AI's stop ends at the same release), the full model waiting has neither. */
static void service_done(void) {
    float down[4] = {0, 0, 0, 0};
    int live = !g_pit_kept;
    if (live) phys_set_jacks4(down);
    memset(g_pit_lift, 0, sizeof(g_pit_lift));
    if (g_pit_stopgo) pen_serve(PEN_STOP_GO);
    closed_pit_served();
    /* The end of a flow the AI began sets the tank to its target (sub_563220). */
    if (live && !g_pit_service && g_pit_fuel_t0 < 1e8f) phys_set_fuel(g_pit_fuel_to);
    if (g_pit_service) {
        PhysSetting *ns = phys_setting_find("GENERAL.NumPitstops");
        int planned = ns ? (int)phys_setting_value(ns) : 0;
        /* The tyres and the setup lines were set on the car when the service began (sub_560670); the fuel is now the
           target (sub_563220). */
        if (live) phys_set_fuel(g_pit_fuel_to);
        service_repair();
        /* The next stop proposes the next planned fuel; the tyre choices stay. */
        g_stops_done++;
        if (planned > 0) fuel_option_from(planned_fuel(g_stops_done + 1 > 3 ? 3 : g_stops_done + 1));
        damage_line();
    }
    stopgo_line();
    g_pit_state = PIT_LEAVING;
    if (!g_pit_ai_stop) results_pit(0);
    g_pit_ai_stop = 0;
    if (g_pit_kept) g_pit_kept_t0 = g_pit_t0;
    g_pit_kept = 0;
    /* No message: the game's only sign is its crew's sound, which never plays (no crew actor, spec_stands 8.10). */
}

/* The player's service under way, for the AI that takes the car over at its stall (ai_player_take, pl_serve_on): its
   times, its jacks' tyre lines and time, the crew's minimum stop's holds, its fuel's flow, its repair's level. */
static void pit_service_view(AiPlayerService *s) {
    int w;
    memset(s, 0, sizeof(*s));
    s->t0 = g_pit_t0;
    s->until = g_pit_release;
    if (g_pit_service) {
        s->lines = g_pit_tire_lines;
        s->mask = g_pit_mask;
        s->tyres = g_pit_jacks_end - g_pit_t0;
        s->repair = g_pit_repaired ? 0 : g_pit_repair;
        for (w = 0; w < 4; w++) {
            s->hold[w] = g_pit_hold[w];
            s->down0[w] = g_pit_down0[w];
            s->lifted[w] = g_pit_lifted[w];
        }
    }
    s->flow = g_pit_fuel_t0 < 1e8f && g_pit_fuel_to > g_pit_fuel_from + 0.05f;
    s->from = g_pit_fuel_from;
    s->to = g_pit_fuel_to;
    s->flow_t0 = g_pit_fuel_t0;
}

/* "<description>, Pit Timer: x.x", the time since the service began (the description with Pitstop Description),
   posted at each step of the service of the player's car, whoever drives it (sub_563750: the stall of the local
   player's vehicle, not its type). */
static void pit_timer_say(void) {
    char *text = g_pit_timer_text;
    const size_t cap = sizeof(g_pit_timer_text);
    if (settings_value("Pitstop Description", 1) > 0.5f && g_pit_desc[0])
        snprintf(text, cap, "%s, %s %.1f", g_pit_desc, lang_tr("Pit Timer:"), g_clock - g_pit_t0);
    else
        snprintf(text, cap, "%s %.1f", lang_tr("Pit Timer:"), g_clock - g_pit_t0);
    hud_message_keyed("pit timer", text, 3);
}

/* Port tool (log.txt, the stop's journal): the player's car standing near its stall, the stop asked, outside the window of
   the service's start (pit_update): once per standstill, where its point R (the front of the car, spec_placement 3.3)
   is against the stall's mark, so that a stop that does not start says why. Nothing of the simulation is read or
   written beyond what pit_update reads. */
static int g_pit_short_said;

static void pit_short_note(const SlotOffset *o) {
    char line[400];
    if (phys_speed() > 0.5f) g_pit_short_said = 0;
    if (g_pit_short_said || phys_speed() > 0.2f || o->dist3 > 12.0f) return;
    if (!(o->dist3 > 5.0f || o->along > 5.0f || o->along < -1.5f || o->across > 1.5f || o->dot < 0.85f)) return;
    g_pit_short_said = 1;
    snprintf(line, sizeof(line), "pitobj: t=%.2f the car stands at its stall outside the service's window: its point R (the car's front) %.2f m %s the "
             "mark, %.2f m across, %.2f m from it, heading %.3f (the window: 1.5 m short to 5 m past, 1.5 m across, 5 m, 0.85): no service "
             "until it stops inside", g_clock, fabsf(o->along), o->along < 0 ? "short of" : "past", o->across, o->dist3, o->dot);
    ai_note(line);
}

/* The Pit Request command (sub_562EE0, read by sub_461870 at every frame of the session, the pause included): nothing or
   a stop done -> requested; requested -> nothing; ignored in the lane and during the service. */
static void pit_request_command(void) {
    if (g_done) return;
    if (g_pit_state == PIT_NONE || g_pit_state == PIT_LEAVING) {
        g_pit_state = PIT_REQUESTED;
        g_pit_request = g_clock;
        crew_show();
        g_ready_said = 0;
        hud_message_remove(lang_tr("Pitstop Unrequested"));
        say(lang_tr("Pitstop Requested"));
        hud_pit_event(1);
    } else if (g_pit_state == PIT_REQUESTED) {
        g_pit_state = PIT_NONE;
        hud_message_remove(lang_tr("Pitstop Requested"));
        say(lang_tr("Pitstop Unrequested"));
    }
}

/* Stopping in the player's box (sub_562EE0, sub_563750, sub_562CA0). */
static void pit_update(const RaceInput *in, float dt) {
    float pos[3], yaw;
    if (g_done) return;
    if (in->pit_request) pit_request_command();
    if (g_pit_state == PIT_REQUESTED) {
        if (!g_ready_said && g_clock - g_pit_request >= phys_hdv("PITMENU", "Preparation", 1, 25.0f)) {
            g_ready_said = 1;
            say(lang_tr("Crew Is Ready For Pitstop"));
        }
        /* The crew gives up silently. */
        if (g_clock - g_pit_request > phys_hdv("PITMENU", "Preparation", 0, 150.0f)) g_pit_state = PIT_NONE;
    }
    if (g_pit_state == PIT_SERVICE) {
        /* The jacks of the service by the tyre lines it applied (sub_563220). */
        if (g_pit_service) {
            float lift[4];
            pit_jacks(g_clock - g_pit_t0, lift);
            phys_set_jacks4(lift);
            memcpy(g_pit_lift, lift, sizeof(g_pit_lift));
        }
        if (g_driver_switch) {
            /* The new driver's bit: the other side drives from now (sub_47F710 at the change). */
            g_driver_switch = 0;
            ai_switch();
            if (g_pit_state != PIT_SERVICE || pl_ai()) return;
        }
        /* The fuel's flow (sub_563220): also the rest of the AI's flow when the car was given back during its service
           (no flow otherwise: its start at 1e9). */
        if (g_clock > g_pit_fuel_t0) {
            float f = g_pit_fuel_from + (g_pit_fuel_to > g_pit_fuel_from ? 1.0f : -1.0f) * g_pit_fuel_rate * (g_clock - g_pit_fuel_t0);
            phys_set_fuel(g_pit_fuel_to > g_pit_fuel_from ? sim_fminf(f, g_pit_fuel_to) : sim_fmaxf(f, g_pit_fuel_to));
        }
        if (g_pit_ai_stop && floorf(g_clock) != floorf(g_clock - dt)) {
            /* The test journal: the rest of the AI's service, the car given back to the player. */
            char line[96];
            snprintf(line, sizeof(line), "pitobj: t=%.2f the AI's service goes on, the player's: fuel %.2f", g_clock, phys_fuel());
            ai_note(line);
        }
        pit_timer_say();
        if (g_clock >= g_pit_release) service_done();
        return;
    }
    if (!g_in_pits || !g_green || !track_pit(stall_pit(), pos, &yaw)) {
        g_pit_arrived = 0;
        return;
    }
    {
        /* The stop/go is served at the stop when chosen on the menu and the car came in under green (sub_560670); it
           lasts the seconds of the first stop/go owed. */
        int chosen = g_pl[PL_STOPGO].count > 1 && g_pl[PL_STOPGO].option == 0;
        int stopgo = chosen && pen_count(PEN_STOP_GO) > 0 && g_pit_green;
        int smart = settings_value("Smart Pitcrew", 1) > 0.5f;
        int skip = (smart ? stopgo : chosen) && !pitmenu("StopGoSimultaneous", 0, 0);
        SlotOffset o;
        slot_offset(pos, yaw, &o);
        if (!(stopgo || g_pit_state == PIT_APPROACH)) {
            g_pit_arrived = 0;
            return;
        }
        if (!g_pit_arrived) pit_short_note(&o);
        /* At the stall (sub_562FD0, spec_placement 3.8): the reference point R within 5 m of PitPos, at most 1.5 m short
           of it and 5 m past it along the stall's axis, 1.5 m across, the heading within acos 0.85, stopped (0.2 m/s)
           short of the mark, under 2 m/s past it. Then the service begins once the car stands at 0.2 m/s (sub_562CA0,
           retried at each frame, the window no longer tested). */
        if (!g_pit_arrived) {
            if (o.dist3 > 5.0f || o.along > 5.0f || o.along < -1.5f || o.across > 1.5f || o.dot < 0.85f) return;
            if (phys_speed() > (o.along > 0 ? 2.0f : 0.2f)) return;
            g_pit_arrived = 1;
        }
        if (phys_speed() > 0.2f) return;
        /* Stopped at its stall in a lane closed to it, without No AI Control: the interface state 2, back to the monitor
           (sub_563750, spec_replacements 8.2). */
        if (!g_pit_can_stop && settings_value("No AI Control", 1) < 0.5f) {
            if (g_monitor_at < 0) g_monitor_at = g_clock;
            return;
        }
        /* The crew waits while the driver is still choosing on the pit page. */
        if (hud_page() == 2 && g_clock - g_pl_key_t < 3.0f) return;
        g_pit_stopgo = stopgo;
        g_pit_stopped = 1;
        /* With STOP/GO = Yes the regular service is skipped: with Smart Pitcrew only when the penalty is really served,
           otherwise as soon as it is chosen, unless StopGoSimultaneous. */
        g_pit_service = g_pit_state == PIT_APPROACH && !skip;
        g_pit_t0 = g_clock;
        g_pit_release = g_clock + (stopgo ? (float)pen_first_secs(PEN_STOP_GO) : 0) + service_time(!g_pit_service);
        if (!g_pit_service) g_pit_fuel_t0 = 1e9f;
        pit_min_stop();
        if (g_net_pit_driver > 0) {
            /* The stop's driver swap (sub_560670 -> sub_528A10): at the service's end and half a second. */
            g_net_pit_swap = g_net_pit_driver;
            g_net_pit_at = (double)g_pit_release + 0.5;
            g_net_pit_driver = -1;
        }
        g_pit_state = PIT_SERVICE;
        g_pit_arrived = 0;
    }
}
#include "simeval_end.h"

static void race_control_reset(void) {
    g_speeding = 0;
    g_pit_state = PIT_NONE;
    g_pit_kept = 0;
    g_pit_kept_t0 = -1.0f;
    g_pl_approach = 0;
    g_pit_can_stop = g_pit_green = 1;
    g_pit_stopped = 0;
    g_pit_arrived = 0;
    g_pit_short_said = 0;
    g_lap_fuel = -1.0f;
    menu_reset();
}

/* Back to the garage with the car reloaded. The grid is only taken when a race is started. */
static void to_start(void) {
    float pos[3] = {0, 0, 0};
    float yaw = 0;
    int placed = 0, pit, spot;
    /* The car reloaded and repaired, the pit opened: the drawing's models and track change (simthread.h). */
    sim_exclusive("reset");
    /* Driven by the AI: the full model back, without a transfer, before it is placed (spec_controle_ia 5.2). */
    ai_drop();
    g_in_pits = 0;
    g_left_garage = 0;
    /* Its garage for the weekend (spec_nombre_adversaires 3.3): searched at its first placement, then kept; without
       one, garage 0 of pit 0 (sub_482E80 as a landmark, the index -1 bounded to 0). */
    if (g_no_player) pit = spot = -1;
    else ai_player_garage(g_pit_group, race_session_is_race(), g_weekend.grid_slot, &pit, &spot);
    g_spawn_pit = pit;
    g_spawn_spot = spot;
    placed = pit >= 0 ? track_garage(pit, spot, pos, &yaw) : track_garage(0, 0, pos, &yaw);
    g_in_pits = placed;
    /* In its garage the stop's state is 4, marked in the lane, the lane worker hidden (sub_47FA60, sub_55E180); the
       crew left as it was (only a change to the state 0 hides it, sub_562B80). The placement forgets the vehicle's
       waypoint (sub_59C540). */
    g_garage4 = placed;
    g_pit_mark = placed;
    g_pit_wp = -1;
    g_worker.state = 0;
    if (placed && pit >= 0) track_open_pit(pit);
    if (!placed) placed = track_teleport(0, pos, &yaw);
    if (!placed) track_grid(0, pos, &yaw);
    /* The placement's start values take the session's weather (weather_restart at the session's start). */
    weather_push();
    phys_place_aiw(pos, yaw, spin_front_z(0));
    crash_reset();
    phys_repair();
    /* Its pieces mended (~Part Half Torn Off, ~Part Torn Off By The Air, ~Hub Damage): the history has it from now on, the
       replay records it (phys_repair's report), and the frame draws it so (spin_car_soft_reload below). */
    hubs_now();
    /* Back in the garage the car is prepared again: new tyres (spec_reglages D.2). */
    phys_new_tyres(15);
    spin_car_repair();
    /* The car reloaded (sub_480D90 -> sub_590210 -> sub_5900A0: every part's record back on the car, the wings, the
       wheels and the DEBRIS; sub_5A71A0: its physics read again from its files): the port's soft pieces back at rest on
       it too. The objects of its pieces and halves knocked off stay where they lie (spec_circuits 10.6). The body's dents
       go with the reset's message at the return to the monitor (body_reset; a new session emptied the lists before,
       sub_58FAF0). Until 25 November 2026 the panels kept their folds and breaks: a wing hung on the car back in its
       garage. */
    spin_car_soft_reload(0);
    phys_take_detached();
    memset(g_zone_dent, 0, sizeof(g_zone_dent));
    g_wing_gone[0] = g_wing_gone[1] = 0;
    g_wheel_lost = 0;
    phys_set_pit_lane(g_in_pits);
    refresh_pose();
    g_eye_valid = 0;
    g_limiter = 0;
    g_headlights = 0;
    race_control_reset();
    /* The stop's state written directly by the placement: the crew as it was (crew_placed). */
    crew_placed();
    /* The car reloaded (sub_480D90, sub_581D10): the vehicle's copy of its wheels for the sounds (grip, force, sliding
       speed, blocks) and its pending hit are those of a car at rest; its next 40 Hz pass writes them again. */
    memset(&g_snd_tyre, 0, sizeof(g_snd_tyre));
    g_hit_j = 0;
    /* Its gear put back by the reload is no gear change (sound_gear_owner); its horn's flag is cleared at the monitor
       (sub_5A6500, type 0, byte_AB8ADC set). */
    g_sound_gear_car = -1;
    g_horn = 0;
}

/* The failures' time scale s of a race (spec_annexes_physique 2.3): the reference race lasts two hours, a shorter one
   wears engines and brakes faster. By laps (GDB RaceLaps known): (RaceLaps 120 / RaceTime + 1) / (laps + 1), RaceTime
   120 by default; by time: 7350 / (60 minutes + 150); the mean of those the race has, 1 without either and outside a
   race. */
static float failure_scale(void) {
    const Session *se = session();
    /* RaceLaps and RaceTime (RaceTimeScaled first) by the rules' four levels (spec_seances 7.4). */
    float ref_laps = scoring("RaceLaps", 0), ref_time = scoring("RaceTimeScaled", -1.0f), sum = 0;
    int n = 0;
    if (!(ref_time > 0)) ref_time = scoring("RaceTime", 120.0f);
    if (!race_session_is_race()) return 1.0f;
    if (se->laps > 0 && ref_laps > 0 && ref_time > 0) {
        sum += (ref_laps * 120.0f / ref_time + 1.0f) / ((float)se->laps + 1.0f);
        n++;
    }
    if (se->seconds > 0) {
        sum += 7350.0f / (se->seconds + 150.0f);
        n++;
    }
    return n ? sum / (float)n : 1.0f;
}

/* ---------- the session's weather (spec_annexes_physique 6, weather.c) ----------
   Emulator test only ("weather=N" in autotest.txt): the Weather option of the test, -1 the player file's. */
static int g_test_weather = -1;

/* The Weather option as the session reads it: the player file's (the season's in a championship) or the test's. The
   game's 4 ("Changing weather") is the port's Variable weather with ~Variable Weather (the spinner's fifth entry is saved
   so, a value the real game reads as its own changing weather): WEATHER_MODE_VARIABLE; the test word "weather=6" too. */
static int weather_option(void) {
    int m = g_test_weather >= 0 ? g_test_weather : (int)settings_value("Weather", 0);
    if (m == 4 && port_on(PORT_VARIABLE_WEATHER)) m = WEATHER_MODE_VARIABLE;
    return m;
}

void race_test_weather(int mode) {
    g_test_weather = mode;
}

/* The session's weather seed (weather.h WeatherSetup.seed; PORTING "Dynamic sky, clouds, weathers and storms (the
   port's own)"): a new one at each session, from the clock's microseconds and a count of the seeds drawn, mixed (never
   0); the test word "wseed=N" fixes it (tests, the smoke, pictures). */
static unsigned g_test_wseed, g_wseeds;
static float g_test_wcond;

void race_test_weather_seed(unsigned seed) {
    g_test_wseed = seed;
}

void race_test_weather_cond(float cond) {
    g_test_wcond = cond;
}

/* Test word "wsteps=C0,T:C,..." (port tool, the trailer's weather): every session's weather a GDB block (mode 5, spec
   6.7) starting dry at the conditions C0, then a step of conditions C at each weather time T (s, the session's clock
   times its time scale), the game's interpolation between them. */
static WeatherBlock g_test_wblock;
static int g_test_wblock_on;

void race_test_weather_steps(const char *text) {
    const char *p = text;
    char *end;
    memset(&g_test_wblock, 0, sizeof(g_test_wblock));
    g_test_wblock.cond = (float)strtod(p, &end);
    if (end == p) return;
    g_test_wblock.air = 20.0f;
    g_test_wblock.track = 22.0f;
    p = end;
    while (*p == ',' && g_test_wblock.nsteps < WEATHER_STEPS) {
        WeatherStep *s = &g_test_wblock.step[g_test_wblock.nsteps];
        s->t = (float)strtod(p + 1, &end);
        if (*end != ':') break;
        s->cond = (float)strtod(end + 1, &end);
        s->air = 20.0f;
        g_test_wblock.nsteps++;
        p = end;
    }
    g_test_wblock_on = 1;
}

static unsigned weather_new_seed(void) {
    uint64_t t = thread_now_us();
    unsigned x = (unsigned)t ^ (unsigned)(t >> 32) ^ (++g_wseeds * 0x9E3779B9u);
    if (g_test_wseed) return g_test_wseed;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x ? x : 1u;
}

/* A replay's seed given back (its port event): the Variable weather's chronology and the sky of the session again. */
static void weather_seed_replayed(const unsigned char *p, int size) {
    unsigned seed;
    if (size < 5) return;
    seed = (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
    if (seed == weather_seed()) return;
    weather_replay_seed(seed, p[4]);
    sky_session();
    {
        char line[160];
        snprintf(line, sizeof(line), "weather: the replay's seed 0x%08X (Weather mode %d): its Variable weather and its sky drawn again", seed, p[4]);
        glview_log(line);
    }
}

/* The session's start time (sub_489470, sub_483AC0; spec_seances 7.3): 9:00, then <Session>Start (h:m[:s]) by the
   rules' four levels (GDB, season, DefaultScoring, root), then the PLR's option (the test day and the race
   RaceStartingTime, Practice1StartingTime, QualifyingStartingTime, WarmupStartingTime; none for practices 2 to 4): 0..1439
   minutes after midnight, -1 the track's, -2 a quarter of an hour drawn between 8:00 and 15:45, -3 any quarter of the
   day (the game's rand). */
static double session_start_time(int kind) {
    static const char *const gdb_keys[8] = {"TestDaystart", "Practice1Start", "Practice2Start", "Practice3Start", "Practice4Start",
                                            "QualifyStart", "WarmupStart", "RaceStart"};
    static const char *const plr_keys[8] = {"RaceStartingTime", "Practice1StartingTime", 0, 0, 0, "QualifyingStartingTime",
                                            "WarmupStartingTime", "RaceStartingTime"};
    char text[72];
    double t = 9.0 * 3600.0, v;
    kind &= 7;
    if ((track_gdb_text(gdb_keys[kind], text, sizeof(text)) || rfm_session_start(g_weekend.rfm, apps_season_name(), kind, text, sizeof(text))) &&
        (v = weather_clock_of(text)) >= 0)
        t = v;
    if (plr_keys[kind]) {
        int m = (int)settings_value(plr_keys[kind], -1.0f);
        if (m >= 0 && m < 1440) t = (double)m * 60.0;
        else if (m == -2) t = (double)(32 + game_rand() % 32) * 900.0;
        else if (m == -3) t = (double)(game_rand() % 96) * 900.0;
    }
    return t;
}

/* A multiplayer client's session weather as the server's (race_net_weather; spec_multijoueur 9.1): its mode, start, scale
   and seed in place of this machine's, for the session they came for (cleared at each session's start). */
static struct {
    int on, mode;
    unsigned seed;
    double start;
    float scale;
} g_net_wx;
/* The Weather mode the session's restart asked (weather_mode gives 5 for a mode 4 file: the server tells the one asked). */
static int g_wx_asked;

/* At each session restart (spec 6.2, 6.4): the PLR's Weather (the season's in a championship), the start time and the
   scale: TimeScaledWeather 1 in a race, RaceTimeScale (or the failures' s with -1), 1 elsewhere, held to [0, 60] and
   truncated to the quarter; modes 4 and 5 read the session's block of the GDB (none: Sunny). */
static void weather_session_restart(void) {
    WeatherSetup su;
    int kind = g_session_count ? session()->kind : SES_TEST;
    float scale = 1.0f;
    memset(&su, 0, sizeof(su));
    su.mode = g_net_wx.on ? g_net_wx.mode : weather_option();
    su.start = g_net_wx.on ? g_net_wx.start : session_start_time(kind);
    g_session_tod_min = (int)(su.start / 60.0);
    /* sigma (spec_seances 7.2): the race RaceTimeScale (-1: the failures' s), the test day RaceTimeScale unless -1, 1 in
       practice, qualifying and warm-up; only with TimeScaledWeather. */
    if (settings_value("TimeScaledWeather", 1) > 0.5f && (race_session_is_race() || kind == SES_TEST)) {
        float r = settings_value("RaceTimeScale", 1);
        scale = r == -1.0f ? (kind == SES_TEST ? 1.0f : failure_scale()) : r;
    }
    su.scale = g_net_wx.on ? g_net_wx.scale : weather_scale_of(scale);
    g_time_scale = su.scale;
    /* Mode 4 reads the file written at the track's load (spec_meteo 8), mode 5 the GDB's block. */
    if (su.mode == 4) su.have_block = wfx_mode4_block(kind, &su.block);
    else if (su.mode == 5) {
        /* The block's choice among blocks of a name reads the session's time scale (flt_9D4B38: the race's or the
           test day's RaceTimeScale whatever TimeScaledWeather says, 1 otherwise), a Lap step the reference lap. */
        float raw = 1.0f;
        if (race_session_is_race() || kind == SES_TEST) {
            float r = settings_value("RaceTimeScale", 1);
            raw = r == -1.0f ? (kind == SES_TEST ? 1.0f : failure_scale()) : r;
        }
        su.have_block = track_weather_block(kind, raw, ai_ref_lap(), &su.block);
    }
    if (g_test_wblock_on && !g_net_wx.on) {
        /* Test word "wsteps=" (the trailer's weather): its block in place of the session's. */
        su.mode = 5;
        su.block = g_test_wblock;
        su.have_block = 1;
    }
    /* Outside the physics: the session (the parc ferme's rain flag from the qualifying on, cleared with a new event)
       and the storms' probabilities (spec_meteo 5.2, 7.2). */
    su.session = kind;
    su.new_event = g_session == 0;
    su.lightning_p = settings_value("Lightning Probability", 1.0f);
    su.thunder_p = settings_value("Thunder Probability", 1.5f);
    /* The session's seed: every draw of its weather and its sky (the port's) start from it. */
    su.seed = g_net_wx.on ? g_net_wx.seed : weather_new_seed();
    su.test_cond = g_net_wx.on ? 0 : g_test_wcond;
    g_wx_asked = su.mode;
    weather_restart(&su);
    {
        char line[200];
        snprintf(line, sizeof(line), "weather: session %d seed 0x%08X (%s), Weather mode %d, start %02d:%02d, scale %.2f", kind, su.seed,
                 g_net_wx.on ? "the server's" : g_test_wseed ? "fixed by the test word wseed" : "drawn for this session", weather_mode(),
                 (int)(su.start / 3600.0), (int)(su.start / 60.0) % 60, (double)su.scale);
        glview_log(line);
    }
    /* The port's sky of this session from its seed (track_set_session ran before the restart, on the last seed). */
    sky_session();
    /* The weather's restart raises its flag of the clouds' maps (sub_5C6860): the replay gets them at the next update. */
    g_rp_sky_said = 0;
    g_rp_wx_t = -1.0e30;
    /* Emulator test only ("weather=9"): a track drying after the rain (no rain, w_on 0.05, w_off 0.40), frozen, for
       the wet band, the rain lights and the AI's wet line (no installed GDB gives one). */
    if (g_test_weather == 9 && !g_net_wx.on) weather_fixed(20.0f, 25.0f, 0, 0.05f, 0.40f);
    weather_push();
    water_session();
    /* the port's rain on the cars: every car dry until it is seen (rainfx.h) */
    rainfx_cars_reset();
    wfx_session(1 + ai_count());
    particles_session();
    vfx_reset();
    memset(&g_snd_tyre, 0, sizeof(g_snd_tyre));
    g_fx_rp_t = -1.0e30;
    g_fx_net_t = -1.0e30;
    memset(g_fx_net_on, 0, sizeof(g_fx_net_on));
    memset(g_fx_rp_on, 0, sizeof(g_fx_rp_on));
}

/* ---- ~Standing Water (port.h; water.h; PORTING "Standing water, puddles and aquaplaning (port choices)") ----
   The session's water runs on the steps' thread, between the steps (never while the workers run): the weather's update
   fills and dries the ponds (water_tick), each step's wheels throw their water out at its end (step_field). The replay
   records the ponds' fill once a second (REPLAY_EV_WATER, the port's); a file's playback gives it back. */
static double g_water_wt; /* the weather's time of the last water update */

static void rp_water_record(void) {
    unsigned char b[112];
    int n, more = 0, guard = 0;
    if (!rp_rec_live() || !water_present()) return;
    do {
        n = water_record(b, (int)sizeof(b), &more);
        if (n > 0) replay_water(g_clock, b, n);
    } while (more && ++guard < 100000);
}

/* ~Dry Line (water.h): the surface in the replay, every 10 s of the session (the whole map at a restart), and the
   journal's line every 10 s; the sun the surface reads. */
static double g_dry_said_t = -1.0e30;
/* Test word "drymap=" (race.h): its times (s of the session's clock), the next one due */
#define DRYMAP_TIMES 32
static float g_drymap_t[DRYMAP_TIMES];
static int g_drymap_n, g_drymap_next;

void race_test_drymap_times(const char *text) {
    const char *p = text;
    char *end;
    g_drymap_n = 0;
    while (g_drymap_n < DRYMAP_TIMES) {
        float v = (float)strtod(p, &end);
        if (end == p) break;
        g_drymap_t[g_drymap_n++] = v;
        if (*end != ',') break;
        p = end + 1;
    }
}

static void rp_surface_record(int t0, int t1) {
    unsigned char b[112];
    int n, more = 0, guard = 0;
    if (!rp_rec_live() || !water_surface_present()) return;
    water_surface_record_range(t0, t1);
    do {
        n = water_surface_record(b, (int)sizeof(b), &more);
        if (n > 0) replay_dry(g_clock, b, n);
    } while (more && ++guard < 1000000);
}

/* The game's sun at the time of day (spec_meteo 2.2, track.c tod_compute's law; here through simmath, the simulation's
   reading): the declination of the year's fraction, the world's axes by Latitude and NorthDirection, P = sin d U + cos d
   (E sin wH + N cos wH); the scene's light comes from (-P_x, |P_y|, -P_z) (the port's shadows and sky), the sun stands
   at (-P_x, P_y, -P_z). */
static void surface_sun(WaterSun *o) {
    float lat, north, yf, decl, wh, cd, sd, cf, sf, cn, sn, U[3], E[3], N[3], P[3], l;
    double H = weather_day_seconds();
    int k;
    memset(o, 0, sizeof(*o));
    if (!track_sun_frame(&lat, &north, &yf)) return;
    decl = 0.41015238f * sim_cosf(6.2831853f * (yf - 0.47f));
    wh = (float)(H * (6.283185307179586 / 86400.0));
    cd = sim_cosf(decl);
    sd = sim_sinf(decl);
    cf = sim_cosf(lat);
    sf = sim_sinf(lat);
    cn = sim_cosf(north);
    sn = sim_sinf(north);
    U[0] = -sn * cf;
    U[1] = sf;
    U[2] = -cn * cf;
    E[0] = -cn;
    E[1] = 0;
    E[2] = sn;
    N[0] = E[1] * U[2] - E[2] * U[1];
    N[1] = E[2] * U[0] - E[0] * U[2];
    N[2] = E[0] * U[1] - E[1] * U[0];
    for (k = 0; k < 3; k++) P[k] = sd * U[k] + cd * (E[k] * sim_sinf(wh) + N[k] * sim_cosf(wh));
    l = sqrtf(P[0] * P[0] + P[1] * P[1] + P[2] * P[2]);
    if (!(l > 1e-6f)) return;
    o->dir[0] = -P[0] / l;
    o->dir[1] = P[1] / l;
    o->dir[2] = -P[2] / l;
    o->ok = 1;
}

/* The surface's update at the weather's (water.h water_surface_weather), dt its weather time: its first slice now, the
   others at the next frames (surface_frame), each slice's tiles recorded in the replay every 10 s of the session (the
   cells whose wetness changed);
   once it is done, the test word's pictures and the journal's line (test word "drylog": a pass over every cell). */
static WeatherState g_dry_ws;
static float g_dry_sun_h;
static int g_dry_journal;
/* the update being recorded (one in ten seconds of the session: its slices' tiles), the last one recorded */
static int g_dry_rec_on;
static double g_dry_rec_t = -1.0e30;

void race_test_drylog(int on) {
    g_dry_journal = on;
}

static void surface_slice_record(void) {
    int t0, t1;
    if (!g_dry_rec_on) return;
    water_surface_last_slice(&t0, &t1);
    if (t1 > t0) rp_surface_record(t0, t1);
}

static void surface_done(void) {
    while (g_drymap_next < g_drymap_n && g_clock >= g_drymap_t[g_drymap_next]) {
        char tag[24];
        snprintf(tag, sizeof(tag), "%05d", (int)g_drymap_t[g_drymap_next]);
        track_surface_picture(tag);
        g_drymap_next++;
    }
    if (g_dry_journal && (g_clock - g_dry_said_t >= 10.0 || g_clock < g_dry_said_t)) {
        char line[400], st[320];
        g_dry_said_t = g_clock;
        water_surface_line(st, sizeof(st));
        snprintf(line, sizeof(line), "dryline: t %.1f s, w_on %.3f w_off %.3f track %.1f C, sun %.3f, %s", g_clock, (double)g_dry_ws.wet_on,
                 (double)g_dry_ws.wet_off, (double)g_dry_ws.track, (double)g_dry_sun_h, st);
        glview_log(line);
    }
}

static void surface_tick(double dt) {
    uint64_t t0 = prof_now();
    WaterSurfWeather sw;
    double H = weather_day_seconds();
    int done;
    weather_state(&g_dry_ws);
    memset(&sw, 0, sizeof(sw));
    sw.dt = dt;
    sw.rain = g_dry_ws.rain;
    sw.cond = g_dry_ws.cond;
    sw.air = g_dry_ws.air;
    sw.track = g_dry_ws.track;
    sw.sigma = (float)(0.5 * (1.0 - sim_cos((6.283185307179586 / 86400.0) * (H - 8100.0))));
    sw.cars = 1 + ai_count();
    sw.scale = weather_scale();
    surface_sun(&sw.sun);
    g_dry_sun_h = sw.sun.dir[1];
    g_dry_rec_on = floor(g_clock / 10.0) != floor(g_dry_rec_t / 10.0) || g_clock < g_dry_rec_t;
    if (g_dry_rec_on) g_dry_rec_t = g_clock;
    done = water_surface_weather(&sw);
    surface_slice_record();
    water_cost_add(WATER_COST_SURFACE, prof_now() - t0, 0);
    if (done) surface_done();
}

/* Each frame without a weather's update: the next slice of the surface's last one. */
static void surface_frame(void) {
    uint64_t t0;
    int done;
    if (!water_surface_pending()) return;
    t0 = prof_now();
    done = water_surface_weather_step();
    surface_slice_record();
    water_cost_add(WATER_COST_SURFACE, prof_now() - t0, 0);
    if (done) surface_done();
}

/* A session's restart: the ponds full on a wet track, empty on a dry one; ~Dry Line's surface the game's two wetnesses
   laid on the cells by the lateral table. */
static void water_session(void) {
    water_restart(weather_rain(), weather_wet_off());
    g_water_wt = weather_time();
    rp_water_record();
    if (water_surface_present()) {
        WeatherState ws;
        weather_state(&ws);
        water_surface_restart(ws.wet_on, ws.wet_off, ws.lat, WEATHER_LAT, ws.track);
        g_dry_said_t = g_dry_rec_t = -1.0e30;
        g_drymap_next = 0;
        surface_tick(0.0);
        /* the session starts on the whole of it, recorded whole */
        while (water_surface_pending()) surface_frame();
        {
            float x0, z0, cell;
            int tw, th, nt;
            water_grid(&x0, &z0, &cell, &tw, &th, &nt);
            rp_surface_record(0, nt);
        }
    }
}

static void water_tick(void) {
    uint64_t t0 = prof_now();
    double wt = weather_time();
    if (!water_present()) return;
    water_weather(wt - g_water_wt, weather_rain(), weather_wet_off());
    water_cost_add(WATER_COST_WEATHER, prof_now() - t0, 0);
    if (water_surface_present()) surface_tick(wt - g_water_wt);
    g_water_wt = wt;
    rp_water_record();
    {
        /* the journal, every 10 s of the session (the replay's check: the same water at the same time) */
        static double said = -1.0e30;
        if (g_clock - said >= 10.0 || g_clock < said) {
            char line[200], st[160];
            said = g_clock;
            water_state_line(st, sizeof(st));
            snprintf(line, sizeof(line), "water: t %.1f s, %s", g_clock, st);
            glview_log(line);
        }
    }
}

/* The wheels of the loaded car on the ground (car 0 the player's, 1 + i the AI car i) for the water they throw out. */
static void water_car_wheels_add(int car, float dt) {
    float x[4], z[4], sp[4], wd[4];
    int m, i;
    if (!(dt > 0)) return;
    if (water_dry_any()) {
        /* ~Dry Line: the player's tyres dry the cells under them at the step's end */
        WaterDryWheel dw[4];
        int dm = phys_dry_wheels(dt, dw);
        water_dry_car(car, dw, dm, weather_lat_band() * ai_ref_lap());
    }
    if (!water_any()) return;
    m = phys_water_wheels(x, z, sp, wd);
    for (i = 0; i < 4; i++) {
        if (m & (1 << i)) water_eject_add(car, x[i], z[i], sp[i] * dt, wd[i]);
    }
}

/* Once per frame after the session clock: the weather's update (once a second) and the physics' copy, read by the
   player's and the AI cars' steps (spec 6.9). N: the session's vehicles, the player and the AI. Then the weather
   outside the physics (spec_meteo): sounds, storms, AI headlights, the effects around the camera of the last view. */
static void weather_step(float dt) {
    uint64_t t0 = prof_now();
    if (weather_frame(dt, g_clock, 1 + ai_count())) {
        rp_weather_record();
        water_tick();
    } else {
        /* ~Dry Line: the next slice of the surface's update */
        surface_frame();
    }
    weather_push();
    prof_add(PROF_WEATHER, prof_now() - t0);
    wfx_frame(dt, g_clock, ai_count());
}

/* ---------- effects (spec_effets; vfx.c the rules, particles.c the reserves) ---------- */

static void snd_tyre_take(const PhysFx *fx) {
    int i;
    for (i = 0; i < 4; i++) {
        g_snd_tyre.g[i] = fx->g[i];
        g_snd_tyre.fmax[i] = fx->fmax[i];
        g_snd_tyre.vc[i] = fx->vc[i];
        g_snd_tyre.roll[i] = fx->ter[i] ? fx->ter[i]->snd_roll : 0;
        g_snd_tyre.skid[i] = fx->ter[i] ? fx->ter[i]->snd_skid : 0;
    }
    /* The point the tyre sounds come from (sub_59FCA0 reads it beside g and Fmax): the physics wheel's centre in the car's
       axes, copied at the same tick (sub_593310 writes its height there each tick). */
    {
        float pos[3], rot[9], d[3];
        int k;
        phys_pose(pos, rot);
        for (i = 0; i < 4; i++) {
            for (k = 0; k < 3; k++) d[k] = fx->hub[i][k] - pos[k];
            for (k = 0; k < 3; k++) g_snd_tyre.pt[i][k] = rot[3 * k] * d[0] + rot[3 * k + 1] * d[1] + rot[3 * k + 2] * d[2];
        }
        g_snd_tyre.pt_on = 1;
    }
}

/* The player's 40 Hz pass (spec_effets 1, 3.1): after a call of its physics whose steps held its collision pass; its
   backfire event (spec 7.1) from any of the call's steps. */
static void fx_player(float dt) {
    PhysFxEvents ev;
    phys_take_fx(&ev);
    if (ev.backfire) vfx_backfire(0, g_clock);
    if (ev.pass) {
        PhysFx fx;
        phys_fx(&fx);
        snd_tyre_take(&fx);
        {
            /* Its discs' glow for its compact state (spec_objets_etat 7: a replay shows the recorded one). */
            PhysProbe pr;
            float glow[4];
            int c;
            phys_probe(&pr);
            for (c = 0; c < 4; c++) glow[c] = spin_body_disc_glow(0, c, pr.brake_temp[c]);
            vfx_set_glow(0, glow);
        }
        vfx_pass(0, &fx, &ev, g_clock, dt, 0);
    }
}

/* The recorder takes the effects' events of the passes (spec_effets 15.2): the backfires, the wall skids, the compact
   states (slot = car: 0 the player, 1 + i the AI car i, as rp_car numbers them). */
static void fx_record(void) {
    VfxRecord r[64];
    int n, k;
    while ((n = vfx_take_records(r, 64)) > 0) {
        /* the multiplayer's: this machine's cars' effects to the other machines (spec_multijoueur 9.1, class 1) */
        for (k = 0; k < n && !g_rp_replay_mode; k++) net_fx_local(r[k].car, r[k].kind, r[k].t, r[k].state, r[k].state_n, r[k].wall);
        if (g_rp_replay_mode || g_rp_instant) continue;
        for (k = 0; k < n; k++) {
            int s = rp_rec_slot(r[k].car);
            if (s < 0) continue;
            if (r[k].kind == 0) replay_fx_state(r[k].t, s, r[k].state, r[k].state_n);
            else if (r[k].kind == 1) replay_backfire(r[k].t, s);
            else replay_wallskid(r[k].t, s, r[k].wall);
        }
    }
}

/* A car's wheels in the world: the model's tyre centres moved by the wheels' offsets (suspension), their lowest point
   (the contact, car space -y by the radius), and half the width of each tyre's mark (spec_effets 8.2). */
static void fx_contacts(int body, const float pos[3], const float rot[9], const float off[4][3], float contact[4][3], float half[4],
                        float hub[4][3], float radius[4]) {
    int c, k;
    for (c = 0; c < 4; c++) {
        float ctr[3], r = 0, l[3], w[3];
        if (!spin_body_wheel_geom(body, c, ctr, &r)) {
            if (radius) radius[c] = 0;
            contact[c][0] = contact[c][2] = 0;
            contact[c][1] = -1.0e30f;
            half[c] = 0;
            if (hub) memcpy(hub[c], pos, sizeof(hub[c]));
            continue;
        }
        for (k = 0; k < 3; k++) l[k] = ctr[k] + off[c][k];
        for (k = 0; k < 3; k++) w[k] = pos[k] + rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
        if (hub) memcpy(hub[c], w, sizeof(hub[c]));
        if (radius) radius[c] = r;
        l[1] -= r;
        for (k = 0; k < 3; k++) contact[c][k] = pos[k] + rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
        half[c] = spin_body_tyre_half(body, c);
    }
}

/* The cars the flow goes round (spec_effets_restants 5), each frame: only when one of the flow keys asks for it (all 0 by
   default and in the profiles installed). The car of the view is the player's, or the AI car followed. */
static void fx_flow_cars(void) {
    static const char *const keys[6] = {"Smoke Flow", "Rainspray Flow", "Spark Flow", "Raindrop Flow", "Tire Emitter Flow", "Engine Emitter Flow"};
    PartFlowCar cars[VFX_CARS];
    int n = 0, i, k, on = 0, ai_n = ai_count();
    for (i = 0; i < 6; i++) on |= settings_value(keys[i], 0.0f) != 0.0f;
    if (!on) {
        particles_flow_cars(0, 0, -1);
        return;
    }
    if (g_driving || rp_on()) {
        PartFlowCar *c = &cars[n];
        float fc[3];
        ReplayView v;
        c->id = 0;
        if (rp_view(-1, &v)) {
            memcpy(c->pos, v.pos, sizeof(c->pos));
            memcpy(c->rot, v.rot, sizeof(c->rot));
        } else {
            player_shown(c->pos, c->rot);
        }
        /* FlowCenter of the car's cockpit info and its feeler box, car space (spec_effets_restants 5). */
        spin_body_flow_center(0, fc);
        memset(c->lo, 0, sizeof(c->lo));
        memset(c->hi, 0, sizeof(c->hi));
        phys_box(c->lo, c->hi, 0);
        for (k = 0; k < 3; k++) c->center[k] = c->pos[k] + c->rot[k] * fc[0] + c->rot[3 + k] * fc[1] + c->rot[6 + k] * fc[2];
        n++;
    }
    for (i = 0; i < ai_n && i + 1 < VFX_CARS && n < VFX_CARS; i++) {
        PartFlowCar *c = &cars[n];
        float fc[3], cg[3];
        if (!ai_present(i) || car_ai_parked(i) || !ai_rival_box(i, c->lo, c->hi, cg)) continue;
        spin_body_flow_center(ai_body(i), fc);
        c->id = 1 + i;
        car_ai_pose(i, c->pos, c->rot);
        for (k = 0; k < 3; k++) c->center[k] = c->pos[k] + c->rot[k] * fc[0] + c->rot[3 + k] * fc[1] + c->rot[6 + k] * fc[2];
        n++;
    }
    particles_flow_cars(cars, n, g_follow_ai >= 0 ? 1 + g_follow_ai : 0);
}

void race_fx_remote(int ai, int kind, double t, const uint8_t *state, int n, const float wall[7]) {
    int c = 1 + ai, s;
    if (ai < 0 || c >= VFX_CARS || !g_active || g_rp_replay_mode) return;
    s = rp_rec_slot(c);
    if (kind == 0 && state && (n == 6 || n == 16)) {
        /* Its sparks at their places on its car and its engine's smokes at its exhaust, as its live passes would give
           them (the car is loaded here; vfx_set_places keeps the first). */
        float places[25][3], rim_r[4], engine_at[3];
        if (ai_fx_places(ai, places, rim_r, engine_at)) vfx_set_places(c, places, rim_r, engine_at);
        memset(g_fx_net_state[c], 0, VFX_STATE);
        memcpy(g_fx_net_state[c], state, (size_t)n);
        g_fx_net_on[c] = 1;
        if (s >= 0 && !g_rp_instant) replay_fx_state(t, s, state, n);
    } else if (kind == 1) {
        vfx_backfire(c, t);
        if (s >= 0 && !g_rp_instant) replay_backfire(t, s);
    } else if (kind == 2 && wall) {
        vfx_wallskid(t, wall, wall + 3, wall[6]);
        if (s >= 0 && !g_rp_instant) replay_wallskid(t, s, wall);
    }
}

/* The remote cars' effects (protocol 15): each one's last compact state from its own machine passed at 40 Hz of the
   session clock on the car as it is shown here, as the game decodes a distant car's (spec_effets 3.3) and as the replay
   passes its cars (fx_replay): its smoke, dust, sparks, spray, engine smokes and flames, and the intensities of its
   skids. */
static void fx_remote_pass(float dt, double t) {
    int i, n = ai_count();
    if (t < g_fx_net_t - 1.0e-4 || t > g_fx_net_t + 1.0) g_fx_net_t = t;
    while (g_fx_net_t + 0.025 <= t) {
        g_fx_net_t += 0.025;
        for (i = 0; i < n && i + 1 < VFX_CARS; i++) {
            float pos[3], rot[9], vel[3], contact[4][3], half[4], hub[4][3], radius[4], steer[4], roll[4], off[4][3];
            if (!g_fx_net_on[1 + i] || !ai_remote(i) || !ai_present(i) || !ai_shown(i, pos, rot, vel)) continue;
            ai_wheels(i, steer, roll, off);
            fx_contacts(ai_own_body(i), pos, rot, off, contact, half, hub, radius);
            vfx_pass_replay(1 + i, g_fx_net_state[1 + i], pos, rot, vel, hub, radius, g_fx_net_t, dt);
        }
    }
}

/* Every frame (spec_effets 8.1): each car on the track lays its skids (the player while driving or replayed, the AI
   cars present and out of their garage); then the effects are aged and their vertices written once for both views. */
static void fx_frame(float dt, double t) {
    float contact[4][3], half[4], steer[4], roll[4], off[4][3], pos[3], rot[9];
    int i, n = ai_count();
    if (!rp_on()) fx_remote_pass(dt, t);
    if (g_driving || rp_on()) {
        ReplayView v;
        if (rp_view(-1, &v)) rp_wheels(&v, steer, roll, off);
        else phys_wheels(steer, roll, off);
        player_shown(pos, rot);
        fx_contacts(0, pos, rot, off, contact, half, 0, 0);
        vfx_skids(0, contact, half, t);
    }
    for (i = 0; i < n && i + 1 < VFX_CARS; i++) {
        if (!ai_present(i) || car_ai_parked(i)) continue;
        car_ai_pose(i, pos, rot);
        car_ai_wheels(i, steer, roll, off);
        /* its own wheels, also while it is shown with the temporary vehicle (Delay Vehicle Graphics: its drawing only) */
        fx_contacts(ai_own_body(i), pos, rot, off, contact, half, 0, 0);
        vfx_skids(1 + i, contact, half, t);
    }
    fx_flow_cars();
    if (g_view_valid) {
        /* The view's axes (those of its view matrix): forward, right = up x forward, up = forward x right. */
        float f[3], r[3], u[3], l;
        int k;
        for (k = 0; k < 3; k++) f[k] = g_view_target[k] - g_view_eye[k];
        l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (l > 1e-6f)
            for (k = 0; k < 3; k++) f[k] /= l;
        r[0] = g_view_up[1] * f[2] - g_view_up[2] * f[1];
        r[1] = g_view_up[2] * f[0] - g_view_up[0] * f[2];
        r[2] = g_view_up[0] * f[1] - g_view_up[1] * f[0];
        l = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (l > 1e-6f)
            for (k = 0; k < 3; k++) r[k] /= l;
        else
            r[0] = 1.0f, r[1] = r[2] = 0.0f;
        u[0] = f[1] * r[2] - f[2] * r[1];
        u[1] = f[2] * r[0] - f[0] * r[2];
        u[2] = f[0] * r[1] - f[1] * r[0];
        particles_frame(dt, t, g_view_eye, f, r, u);
    } else {
        particles_frame(dt, t, 0, 0, 0, 0);
    }
}

/* The replay's effects (spec_effets 15.2): the cars' compact states re-emitted at 40 Hz of the replay time going
   forward, from the replayed poses; going back, the marks laid after the time go and the states wait for new ones. */
static void fx_replay(float dt) {
    double t = replay_time();
    int c;
    if (t < g_fx_rp_t - 1.0e-4 || t > g_fx_rp_t + 1.0) {
        if (t < g_fx_rp_t - 1.0e-4) {
            particles_rewind(t);
            memset(g_fx_rp_on, 0, sizeof(g_fx_rp_on));
        }
        g_fx_rp_t = t;
    }
    while (g_fx_rp_t + 0.025 <= t) {
        g_fx_rp_t += 0.025;
        for (c = 0; c <= RP_CARS && c < VFX_CARS; c++) {
            ReplayView v;
            float contact[4][3], half[4], hub[4][3], radius[4], steer[4], roll[4], off[4][3];
            int ai = c - 1;
            if (!g_fx_rp_on[c] || !rp_view(ai, &v)) continue;
            rp_wheels(&v, steer, roll, off);
            fx_contacts(ai < 0 ? 0 : ai_body(ai), v.pos, v.rot, off, contact, half, hub, radius);
            vfx_pass_replay(c, g_fx_rp_state[c], v.pos, v.rot, v.vel, hub, radius, g_fx_rp_t, dt);
        }
    }
    fx_frame(dt, t);
}

/* A replayed slot's car: 0 the player, 1 + i the AI car i, -1 none. */
static int fx_car_of_slot(int slot) {
    int i;
    if (slot == rp_slot(-1)) return 0;
    for (i = 0; i < ai_count() && i < RP_CARS; i++) {
        if (rp_slot(i) == slot) return 1 + i;
    }
    return -1;
}

static void weather_push(void) {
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

/* The formation's speed Vf: FormationSpeedKPH (the rules' four levels, 80 by default; not above 0: 80), m/s as the game
   keeps it (flt_9D4B70, set by sub_489470 beside Vp: the km/h x 0.2777777777777778 in double, stored as a float,
   game_kph_ms; 22.222221 at 80 km/h). Every reader takes it: the formation, the caution's files and queue judge, the
   lane's braking mark. Until 26 November 2026 the port took km/h / 3.6f, one float above at 80 km/h. */
static float formation_vf(void) {
    float vf = scoring("FormationSpeedKPH", 80.0f);
    if (!(vf > 0)) vf = 80.0f;
    return game_kph_ms(vf);
}

static void rp_instant_end(void);

/* The sessions begun (a restart is a new one) and how the last one began (0 the next session or the weekend's first, 1
   the race again, 2 the weekend again): the multiplayer's server tells its clients (net.c). */
static unsigned g_serial;
static int g_session_how, g_next_how;

static void start_session(int index) {
    /* A session's start shows every car with its own graphics (sub_461680 -> sub_481640). */
    delayed_graphics_load("a session's start");
    g_serial++;
    g_session_how = g_next_how;
    g_next_how = 0;
    /* A change of session at the monitor (NEXT SESSION, Restart Race, Restart Weekend) ends an instant replay still
       playing there (Auto Monitor Replay's or the Instant Replay command's, the tape delay), as getting in does
       (sub_44AD50: the camera of its start back, no bars): it plays the recording of the session that ends here
       (rp_end), and a request left for it goes too. Until 25 November 2026 the port kept playing it into the next
       session. */
    if (g_rp_instant) {
        rp_instant_end();
        glview_log("replay: the monitor's instant replay ended by a change of session");
    }
    g_rp_monitor_req = 0;
    rp_end();
    g_session = index;
    g_sim_done = 0;
    g_exit_menu = 0;
    g_drive_own = g_drive_other = 0;
    /* The career counts the player's sessions; none without the player's car (the kiosk; sub_4711E0 tests byte_73476D). */
    if (g_start_hook && !g_rp_replay_mode && !g_no_player) g_start_hook(g_sessions[index].kind, g_weekend.grid_slot + 1);
    /* The results' block of the session (spec_menus_seance_options 3.1): its date, laps and minutes; the field is
       listed by start_field. */
    results_session_open(g_sessions[index].kind, g_sessions[index].laps, g_sessions[index].seconds / 60.0f);
    phys_set_failure_scale(failure_scale());
    g_net_wx.on = 0;
    weather_session_restart();
    g_green_said = 0;
    g_race_started = 0;
    g_green = 0;
    g_done = 0;
    g_finish_status = g_dnf_why = 0;
    g_finish_t = 0;
    g_monitor_at = -1.0f;
    g_after_end = 0;
    steward_reset();
    g_lights_t0 = -1.0f;
    g_left_slot = 0;
    g_fuel_per_lap = 0;
    g_start_mode = start_mode();
    g_arcade = (int)settings_value("ArcadeSupport", 0.0f);
    ai_set_arcade(g_arcade);
    /* The steward's restart (sub_489470): no Space seen, no skip; a race with reconnaissance laps (the PLR's
       Reconnaissance of the mode set) opens its pit exit at 30 s and starts its procedure Recon Pit Open + Recon Pit
       Closed seconds later. */
    g_space = g_skip = 0;
    g_skip_at = 0;
    g_cls_on = g_cls_seen = g_cls_banner = 0;
    ov_reset();
    gap_reset();
    g_recon = g_sessions[index].kind == SES_RACE && settings_value("Reconnaissance", 0) >= 0.5f ? 1 : 0;
    g_recon_t0 = 30.0f;
    g_recon_end = g_recon_t0 + recon_option("Recon Pit Open", 300.0f) + recon_option("Recon Pit Closed", 150.0f);
    g_recon_text[0] = 0;
    /* The grid of the session (sub_41E420 as a landmark): [ALTGRID] in a race whose start location is not 0. */
    track_set_start_loc(g_sessions[index].kind == SES_RACE ? start_loc() : 0);
    sound_session(g_sessions[index].kind);
    g_clock = 0;
    /* Each new session puts the track's objects back (DynMan::Restart, spec_circuits 4.7) and sets the VisGroups of the
       session (spec 1.6). */
    objects_set_clock(0);
    objects_reset();
    /* And every car's body back at rest (sub_590210 with its first argument 1: sub_58FAF0). */
    dents_clear();
    g_obj_acc = 0;
    memset(g_ai_mass, 0, sizeof(g_ai_mass));
    track_set_session(g_sessions[index].kind);
    g_over = 0;
    g_checkered = 0;
    g_best_lap = 0;
    g_prev_best = 0;
    memset(g_best_split, 0, sizeof(g_best_split));
    reset_timing();
    /* The server's race in multiplayer (sub_4647E0, the grid's places set: "Multiplayer mode: setting vehicle places for
       RACE"): every car's garage searched again in the slots' order; its clients take the result (spec_multijoueur
       8.10). */
    if (g_net_mode == 1 && g_sessions[index].kind == SES_RACE) ai_garages_again(g_pit_group, g_weekend.grid_slot);
    to_start();
    crew_session_start();
    /* A new session: the lap's word from nothing, the AI's copy of the car made again at its first switch. */
    g_ctl_word = 0;
    g_ctl_next = 0;
    start_field(0);
    /* The race's loading makes the two files of a formation or a rolling start (sub_489470 -> sub_486800) with the
       field where it stands (its garages with the reconnaissance): the player's car handed to the AI in the
       reconnaissance runs the formation's states on them (spec_formation 9). */
    if (race_session_is_race() && (g_start_mode == START_FORMATION || g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING))
        ai_files_load(g_start_mode == START_FORMATION ? 1 : 2, formation_vf(), race_pit_vp(), g_weekend.grid_slot);
    /* The race's script, its walkthrough's hostesses (sub_489470 state 7; spec_mods_seuls 5, 8). */
    phase2_session();
    rp_begin();
    /* The AI's line of the player's car once a second (aitoggle: bot ...) restarts with the session's clock. */
    g_ai_log_next = 0;
    {
        /* Port tool (log.txt): the session begun, and for a race how it will start, so that a log says at once which
           session a player was in (a freeze reported in a practice was taken for a stuck start, 18 November 2026). */
        static const char *const starts[5] = {"standing", "formation then standing", "rolling (safety car)", "track default", "fast rolling"};
        char line[256];
        if (race_session_is_race())
            snprintf(line, sizeof(line), "session: %s begins (type %d, %d AI); start %s, start location %d, walkthrough %d, reconnaissance %d",
                     race_session_name(), g_sessions[index].kind, ai_count(), starts[g_start_mode >= 0 && g_start_mode < 5 ? g_start_mode : 0], start_loc(),
                     walkthrough(), g_recon);
        else
            snprintf(line, sizeof(line), "session: %s begins (type %d, %d AI)", race_session_name(), g_sessions[index].kind, ai_count());
        glview_log(line);
    }
    /* A race without the local player's car (the kiosk's): nobody gets in, the start procedure goes on from state 7 of
       sub_489470 at once (its phase: reconnaissance, walkthrough or the start, chosen without the player), as the game's
       session runs it; with a player it begins when the car is taken (race_start_drive). */
    if (g_no_player && race_session_is_race() && !g_race_started && g_recon != 1 && g_recon != 2) race_procedure_begin();
}

/* A distance or time of the track (spec_reglages E.2): the GDB, then the rFm's DefaultScoring, then the rFm's root;
   fallback without any. */
static float track_reference(const char *key, float root, float fallback) {
    float v = scoring(key, -1.0e30f);
    if (v > -1.0e29f) return v;
    return root > 0 ? root : fallback;
}

/* The race's laps and minutes from the finish criterion (spec_reglages E.2, rounding to the nearest):
   0: laps = R(RaceLaps x Race Length), at least 2, minutes = R(Race Length x RaceTime + 0.25), both limits;
   1: the mode's laps, no time limit; 2: the mode's time, no lap limit; 3: both. RaceTimeScaled replaces RaceTime.
   The first limit reached ends the race. */
static void race_length(RaceWeekend *w) {
    const Rfm *rfm = w->rfm;
    int laps = w->race_laps;
    float minutes = w->race_minutes;
    switch (w->finish_criteria) {
    case 0: {
        float ref_laps = track_reference("RaceLaps", rfm ? (float)rfm->race_laps : 0, 5);
        float ref_time = track_reference("RaceTimeScaled", -1.0f, -1.0f);
        if (!(ref_time > 0)) ref_time = track_reference("RaceTime", rfm ? rfm->race_minutes : 0, 120);
        laps = (int)rintf(ref_laps * w->race_length);
        if (laps < 2) laps = 2;
        minutes = rintf(w->race_length * ref_time + 0.25f);
        break;
    }
    case 2:
        laps = 0;
        break;
    case 3:
        break;
    default:
        minutes = 0;
        break;
    }
    if (laps < 0) laps = 0;
    if (laps > 1500) laps = 1500;
    if (minutes < 0) minutes = 0;
    if (minutes > 1440) minutes = 1440;
    /* Laps and time both 0: a race without an end, as the game runs it (spec_seances 4.2). */
    w->race_laps = laps;
    w->race_minutes = minutes;
}

/* The player's aids' line and GarageDepth (below, before race_update). */
static float g_garage_depth;
static int aid_line_get(int index, PhysWaypoint *o);
static int aid_line_nearest(const float pos[3], int hint);

/* ---------- Pit boxes (spec_modeles_voiture 6.4.4) ---------- */

static char g_pitbox_note[128];

/* The player's car's livery maps of the pit crew's slots for the port's animated crew (crew.ini Livery=, CrewView.livery),
   0 each when the car has none or no set names the slot. */
static unsigned g_crew_lv[CREW_LIVERY_SLOTS];

/* The player's car's livery on its crew (spec_modeles_voiture 6.7), once the car is loaded. The game makes its crew and
   lane worker inside the player's car's load, before the car's own scene, whose generic materials it then renames for
   the car and gives the car's livery files (sub_47FF90: sub_5626D0, then sub_590CB0: sub_589120, sub_58B0A0): a generic
   material of STARTBOX.GMT or a TRACKWORKER*.GMT (none on the installation) wears the player's car's map of its slot,
   by the car's own candidates, else keeps its own map. The port's animated crew (a port feature) takes the car's maps
   of the pit crew's slots its sets' crew.ini Livery= names. */
static void crew_liveries(void) {
    unsigned mask = track_actor_liveries(), lent = crew_livery_slots();
    char line[300], file[112];
    int s;
    for (s = 0; s < 32; s++) {
        unsigned tex;
        int n;
        if (!(mask & (1u << s))) continue;
        tex = spin_player_slot_tex(s, file, sizeof(file));
        n = track_set_actor_livery(s, tex);
        snprintf(line, sizeof(line), "pitcrew: the game's crew's material %s: %s", spin_generic_name(s),
                 tex ? "the car's map" : "no file of the car: its own map");
        if (tex) snprintf(line + strlen(line), sizeof(line) - strlen(line), " %s (%d batches)", file, n);
        glview_log(line);
    }
    for (s = 0; s < CREW_LIVERY_SLOTS; s++) {
        g_crew_lv[s] = 0;
        if (!((lent >> s) & 1)) continue;
        g_crew_lv[s] = spin_player_slot_tex(CREW_LIVERY_FIRST + s, file, sizeof(file));
        snprintf(line, sizeof(line), "pitcrew: animated crew: the player's car's %s map: %s", spin_generic_name(CREW_LIVERY_FIRST + s),
                 g_crew_lv[s] ? file : "none (the set's own map)");
        glview_log(line);
    }
}

/* Called at each session start and when the race puts the field on the grid (start_field: car models loaded, pits
   given; the port's only moments for both). For every pit with a PITBOXnn box, the car with the lowest slot (the
   player 0, AI car i 1 + i), in the race the lowest grid place, puts its map on the material; a car without a map
   file leaves the box as it is; a pit without a car is not touched. Nothing in a replay. */
static void pitboxes_update(void) {
    int who[52], key[52];
    int race = race_session_is_race(), n = ai_count(), boxes = 0, maps = 0, p, i;
    g_pitbox_note[0] = 0;
    if (g_rp_replay_mode || !track_pitbox_any()) return;
    for (p = 0; p < 52; p++) who[p] = -2;
    if (g_spawn_spot >= 0 && g_spawn_pit >= 0 && g_spawn_pit < 52) {
        who[g_spawn_pit] = -1;
        key[g_spawn_pit] = race ? g_weekend.grid_slot : 0;
    }
    for (i = 0; i < n; i++) {
        int pit, place, k;
        if (!ai_present(i) || !ai_pit_info(i, &pit, &place) || pit < 0 || pit >= 52) continue;
        k = race ? place : 1 + i;
        if (who[pit] == -2 || k < key[pit]) {
            who[pit] = i;
            key[pit] = k;
        }
    }
    for (p = 0; p < 52; p++) {
        unsigned tex;
        if (who[p] == -2 || !track_pitbox_ready(p)) continue;
        boxes++;
        if (who[p] == -1) {
            tex = spin_player_pitbox_tex(p + 1);
        } else {
            char dir[PATH_CAP], livery[96];
            ai_livery(who[p], dir, sizeof(dir), livery, sizeof(livery));
            tex = spin_pitbox_tex(dir, livery, p + 1);
        }
        if (track_set_pitbox(p, tex)) maps++;
    }
    snprintf(g_pitbox_note, sizeof(g_pitbox_note), "pitbox: %d occupied boxes, %d with a car's map, maps %u KiB", boxes, maps,
             spin_pitbox_bytes() / 1024u);
}

const char *race_pitbox_note(void) {
    return g_pitbox_note;
}

/* The loading screen once more, for the GPU memory budget's plans (glview_budget_settle). */
static TrackProgress g_settle_progress;

static void settle_frame(void *ctx) {
    if (g_settle_progress) g_settle_progress(ctx, 1.0f, "");
}

int race_load(const char *gdb_path, const char *veh_path, const RaceWeekend *weekend, TrackProgress progress, void *ctx) {
    /* GPU memory budget (port, glview.h): what the textures of the cars took at the game's level the last time this
       car met this field, else twice the showroom car's (its race model adds the cockpit), as hints. */
    static char hint_key[400];
    static unsigned hint_player, hint_opp;
    char key[400];
    int plan_cars = 0, plan_models, k;
    /* The pit box maps of the last track go with it, and the car's maps lent to its crew (crew_liveries). */
    spin_pitbox_release();
    memset(g_crew_lv, 0, sizeof(g_crew_lv));
    ai_weekend_begin();
    /* The kiosk's bars over the monitor open (race_kiosk_begin closes them in its session). */
    g_mon_lb = g_mon_lb_to = 0;
    /* The player's pit crew is made with its vehicle at the track's load (sub_480B90 -> sub_47FF90 -> sub_5626D0): a new
       instance, hidden, off the car. Until 22 November 2026 the port kept the last track's crew: after a stop left it
       shown at the stall (state 4 in the garage), a new track's first Drive found it shown again. */
    g_crew.shown = g_crew.served = g_crew.state = g_crew.called = g_crew.ended = 0;
    g_crew_kinds_said = 0;
    g_crew.t0 = -1.0f;
    /* The port's AI cars' crews too (~AI Pit Crews). */
    ai_crews_reset(0);
    str_copy(g_cin_gdb, sizeof(g_cin_gdb), gdb_path ? gdb_path : "");
    str_copy(g_cin_veh, sizeof(g_cin_veh), veh_path ? veh_path : "");
    plan_models = g_rp_replay_mode ? 0 : ai_field_plan(&plan_cars);
    snprintf(key, sizeof(key), "%s|%d|%d", veh_path ? veh_path : "", plan_models, plan_cars);
    if (strcmp(key, hint_key) != 0) {
        /* First meeting: the showroom's car stands for the player's race model (measured: GT ONE 57.9 MiB in the
           showroom, 64.9 in the race; 32 MiB without one), and an opponent model for 5 MiB at Opponent Detail 2
           (RallyWorld's five: 0.8 to 9.7 MiB), 3.5 times more or less for each level of detail. */
        int od = (int)settings_value("Opponent Texture Override", -1.0f);
        if (od < 0) od = (int)settings_value("Opponent Detail", 1.0f);
        hint_player = veh_path ? spin_showroom_tex_kib(veh_path) : 0;
        if (!hint_player) hint_player = 32u * 1024u;
        hint_opp = (unsigned)plan_models * 5120u;
        for (k = od; k < 2; k++) hint_opp = hint_opp * 2u / 7u;
        for (k = od; k > 2; k--) hint_opp = hint_opp * 7u / 2u;
    }
    /* The showroom's car goes first, and vitaGL gives its memory back a few frames later (frames of the port, choice ~Load
       Pauses: the game presents nothing before its scene's first picture). */
    spin_release_showroom();
    for (k = 0; k < 6 && progress && port_on(PORT_LOAD_PAUSES); k++) progress(ctx, 0.0f, "");
    glview_budget_begin(plan_models, plan_cars, hint_player, hint_opp);
    g_settle_progress = progress;
    glview_budget_settle(progress ? settle_frame : 0, ctx);
    spin_budget_models(plan_models);
    /* The sounds first (port; they were read last): the samples stay for the whole session, and read after the track
       and the cars they sat at the top of the heap, above every hole the loads had left. The heap's top then rose with
       each big file read later (the safety car's 22 MiB GMT at the first tick of a race). The tyre wall's sample
       follows the track's TDF below (sound_tdf_coll). */
    sound_tdf_coll("", "");
    sound_tdf_road("", "");
    sound_car_load(veh_path);
    sound_track_load(gdb_path);
    glview_heap_watch("before the race load's sounds, or reading them");
    glview_mem_log("before the track");
    g_active = track_load(gdb_path, progress, ctx);
    /* The game's loading screen: the scene's end, a picture at 0.8 (loadbar.h, sub_4900B0). */
    if (progress && g_active) loadbar_scene_end();
    glview_heap_watch("loading the track");
    glview_mem_log("after the track's load");
    /* The player's collision pass meets the track's free objects (spec_collisions_joueur 12); the TDF's own collision
       sounds replace the tyre wall's (spec_circuits 3.5). */
    phys_set_objects(g_active ? objects_phys() : 0);
    /* The cars' pieces knocked off become objects (spec_circuits 4.9): their instances come from the cars' models. */
    objects_set_part_source(g_active ? piece_source : 0, g_active ? piece_slot_car : 0);
    /* The track's side of the collision passes in the game's order (spec_collisions_joueur 25); the objects' own pass
       around the player's when no general pass runs. */
    phys_set_track_query(g_active ? track_feelers_game : 0);
    phys_set_objects_tick(g_active ? obj_tick_advance : 0, g_active ? obj_tick_pass : 0);
    objects_record(!g_rp_replay_mode);
    sound_tdf_coll(track_coll_sound(0), track_coll_sound(1));
    sound_tdf_road(track_road_sound(0), track_road_sound(1));
    {
        /* The scene's sounding objects (spec_son 7): the crowd's regions and the like, and the start lights' place. */
        float p[3];
        int type, k;
        for (k = 0; track_sound_object(k, &type, p); k++) {
            if (type == 100) sound_lights_at(p);
            else sound_emitter(type, p);
        }
    }
    /* The AI reads the event's PitWindow / PitStopStrategies (GDB) and the AIW's line keys from these files. */
    ai_set_track_files(gdb_path);
    /* What Autocalibrate AI Mode says goes to the chat and the message centre (spec_petits_systemes 2). */
    ai_set_learn_hook(learn_event);
    /* The AI's stops given to the port's animated crews' minimum stop (~Pit Crew Sets The Minimum Stop). */
    ai_stop_hook(crew_stop_hook);
    /* The vehicles' recorded sounds and the storms reach the replay's recorder (spec_replay 10.1, 10.6). */
    sound_set_vehicle_ask_hook(rp_vehicle_sound);
    wfx_set_storm_hook(rp_storm);
    memset(g_rp_dent, 0, sizeof(g_rp_dent));
    g_rp_wx_t = -1.0e30;
    g_rp_sky_said = 0;
    g_driving = 0;
    g_message[0] = 0;
    if (weekend) {
        g_weekend = *weekend;
    } else {
        memset(&g_weekend, 0, sizeof(g_weekend));
        g_weekend.test_day = 1;
    }
    race_length(&g_weekend);
    build_sessions(&g_weekend);
    g_grid_slot0 = g_weekend.grid_slot;
    g_weekend_m = 0;
    str_copy(g_veh_path, sizeof(g_veh_path), veh_path ? veh_path : "");
    g_temp_body = -1;
    pylon_numbers_forget();
    /* The car's drivers (spec_stands 8.11) and the compounds held for the weekend (spec_stands 8.9). */
    drivers_read(g_veh_path);
    g_cmp_hold[0] = g_cmp_hold[1] = g_cmp_hold[2] = g_cmp_hold[3] = -1;
    /* A new weekend: its field is drawn at its first session (Add AI and Boot then change it), no qualifying grid; a
       championship's grid is the season's (spec_championnat 13 No. 6). */
    ai_weekend_begin();
    if (weekend && weekend->grid_of_slot && weekend->grid_n > 0) ai_set_grid(weekend->grid_of_slot, weekend->grid_n);
    g_weekend.grid_of_slot = 0;
    g_weekend.grid_n = 0;
    if (g_active) {
        phys_set_track_mults(track_gdb_value("PlayerTireWear", 1.0f), track_gdb_value("PlayerFuelMult", 1.0f));
        {
            /* The physics draws in the game's shared tables, the effects' (damage, parts, failures, misfires). */
            const float *tu, *tnu;
            unsigned char *tc;
            particles_shared_tables(&tu, &tnu, &tc);
            phys_set_shared_tables(tu, tnu, tc);
        }
        {
            /* The HDV is merged with the upgrade levels: the player's installed ones, then the track's TrackConfig
               entry, and the GDB may ask for the restrictor plate engine (spec_physique_inventaire 3.3, 4.15.1). */
            const char *types[32];
            int levels[32], n = 0;
            if (strcasecmp(apps_vehicle_path(), veh_path) == 0) n = apps_upgrade_levels(types, levels, 32);
            phys_set_track(gdb_path);
            phys_set_upgrades(types, levels, n);
        }
        {
            /* The series' Drafting{} for every vehicle's wake (spec_annexes_physique 4.2). */
            const Rfm *rfm = rfm_current();
            phys_set_drafting(rfm ? rfm->draft : 0, rfm ? rfm->draft_mask : 0);
        }
        /* The game's loading screen for the cars (sub_4612F0): a picture at 0.8, then one after each car of the session's
           (the player's, then each opponent's in ai_start). */
        if (progress) loadbar_vehicles_start(1 + plan_cars);
        /* The physics takes the wheels from the car's race model (LFTIRE..RRTIRE, spec_modeles_voiture 3.6), not from
           the showroom's spinner GEN: it is brought in first, its GEN tokens of the levels its HDV is merged with (the
           vehicle's list +0x5F30: the installed levels, or a replay's code, then the track's configuration;
           spec_son 19.3). */
        {
            static SpinUpgradePick picks[32];
            const char *types[32];
            int levels[32], n = phys_veh_levels(veh_path, 0, types, levels, 32), i;
            for (i = 0; i < n; i++) {
                picks[i].type = types[i];
                picks[i].level = levels[i];
            }
            spin_race_model(veh_path, picks, n);
        }
        /* Its livery on its crew (the game makes the crew inside this car's load). */
        crew_liveries();
        if (progress) loadbar_vehicle();
        /* The rear view's target at this cockpit's size, before the opponents load (GPU memory budget). */
        cockpit_reserve_mirror();
        glview_heap_watch("loading the player's car");
        phys_load(veh_path);
        /* Its steering wheel's rotation and power steering (~Steering Per Car; steering.h). */
        steering_car();
        {
            /* The pieces of its race model that can come off (sub_590CB0, sub_5A1630), before the field copies it. */
            PhysPartModel pm;
            if (spin_part_model(0, &pm)) phys_set_part_model(&pm);
        }
        g_mass = phys_hdv("GENERAL", "Mass", 0, 1000.0f);
        {
            /* The line and GarageDepth for the player's aids (spec_aides 0, 3.5). */
            static const PhysLine line = {aid_line_get, aid_line_nearest};
            phys_set_line(track_line_count() > 0 ? &line : 0);
            g_garage_depth = sim_fmaxf(0.0f, track_gdb_value("GarageDepth", 0));
            {
                /* The multiplayer's re-simulation (netreplay.h): the session's side of the player's physics, the same for
                   the server's copy of a client's car and the self-test's. */
                const Rfm *rfm = rfm_current();
                NetReplayTrack rt;
                memset(&rt, 0, sizeof(rt));
                rt.gdb_path = gdb_path;
                rt.veh_path = veh_path;
                rt.tire_wear = track_gdb_value("PlayerTireWear", 1.0f);
                rt.fuel_mult = track_gdb_value("PlayerFuelMult", 1.0f);
                rt.draft = rfm ? rfm->draft : 0;
                rt.draft_mask = rfm ? rfm->draft_mask : 0;
                rt.line = track_line_count() > 0 ? &line : 0;
                rt.query = track_feelers_game;
                netreplay_set_log(glview_log);
                netreplay_track(&rt);
            }
        }
        load_cameras(gdb_path, veh_path);
        {
            /* The driver's head rests at the cockpit's eye: Eyepoint + the COCKPIT camera's PositionOffset. */
            const LocalCam *ck = local_cam("COCKPIT");
            float eye[3] = {0, 0, 0};
            if (ck) add3(g_eyepoint, ck->pos, eye);
            phys_head_setup(veh_path, eye);
        }
        g_last_follow = -2;
        g_watch = -1;
        g_cam_pending = g_cam_lead = 0;
        apply_starting_view();
        veh_value(veh_path, "PitGroup");
        if (!g_veh_value[0]) veh_value(veh_path, "Team");
        str_copy(g_pit_group, sizeof(g_pit_group), g_veh_value);
        /* Weather 4: the game writes <track>weather.txt at the track's load (spec_meteo 8); the port in its data folder. */
        if (weather_option() == 4) wfx_mode4_prepare(apps_root(), gdb_path, g_weekend.rfm);
        if (!g_rp_replay_mode) results_open();
        results_on_cross(rp_cross);
        glview_heap_watch("setting the player's car up (physics, cameras)");
        {
            /* A championship's weekend starts at the season's session (LOAD CIRCUIT: sub_4647E0(1), then RaceSession). */
            int first = 0, i;
            for (i = 0; g_weekend.first_kind > 0 && i < g_session_count; i++) {
                if (g_sessions[i].kind == g_weekend.first_kind) {
                    first = i;
                    break;
                }
            }
            start_session(first);
        }
        glview_heap_watch("starting the first session (the field's models)");
        sound_car_mode(SOUND_CAR_MONITOR);
        g_sound_gear = phys_gear();
        g_sound_gear_car = -1;
    } else {
        sound_car_unload();
        sound_track_unload();
    }
    /* The plan's needs become the next load's hints for the same car and field. */
    if (g_active) {
        str_copy(hint_key, sizeof(hint_key), key);
        hint_player = glview_budget_need_kib(GLM_PLAYER_TEX);
        hint_opp = glview_budget_need_kib(GLM_OPP_TEX);
    }
    spin_budget_models(0);
    /* The game's last picture, at 1 (its picture let go); the port's frames after it show the same. */
    if (progress) loadbar_finish();
    if (g_active) track_textures_finish(progress, ctx);
    else spin_restore_showroom();
    glview_budget_end();
    glview_budget_settle(0, 0);
    snprintf(g_status, sizeof(g_status), "%s | %s | cams %d+%d", track_status(), phys_status(), g_vc_player.count, g_tcam_count);
    /* Force feedback: the session's start (Reset FFB Time from now). */
    if (g_active) ffb_session_start();
    return g_active;
}

const char *race_status(void) {
    return g_status;
}

void race_unload(void) {
    steering_reset();
    g_drone = 0;
    drone_stop();
    /* Leaving the track (Steward::Post, sub_48D5C0 as a landmark): a championship race not over is simulated to its end
       first (LEAVE TRACK, spec_menus_seance_options 2.6), then the session is closed and the results written. */
    if (g_active && !g_rp_replay_mode && g_session_count) {
        if (race_session_is_race() && g_green && settings_is_champ() && !g_sim_done) race_finish_session();
        session_close();
        results_weekend_close();
    }
    phys_set_line(0);
    netreplay_track(0);
    pylon_numbers_forget();
    /* A session left paused gives its sounds back. */
    if (g_paused) sound_pause_car(0);
    g_paused = 0;
    if (g_rp_instant) {
        replay_instant_close();
        g_rp_instant = 0;
    }
    rp_end();
    if (g_rp_replay_mode) {
        replay_file_close();
        /* The replayed vehicles' upgrade codes end with the replay. */
        phys_set_upgrade_code(0, 0, 0);
    }
    g_rp_replay_mode = 0;
    g_rp_mapped = 0;
    spin_focus_release();
    sound_car_mode(SOUND_CAR_OFF);
    sound_car_unload();
    sound_track_unload();
    phys_set_objects(0);
    objects_set_part_source(0, 0);
    phys_set_track_query(0);
    phys_set_objects_tick(0, 0);
    /* The weekend's car models go with the track (they were kept from session to session), and before it: their
       meshes may lie in the block the track keeps for big files (track.h). */
    spin_drop_bodies();
    track_unload();
    spin_pitbox_release();
    memset(g_crew_lv, 0, sizeof(g_crew_lv));
    g_active = 0;
    g_driving = 0;
    ai_reset();
    /* Force feedback: the session left for the menus (the effects made again at zero, sub_4BC7C0). */
    ffb_session_end();
}

int race_active(void) {
    return g_active;
}

/* The race's start procedure (the port starts it at the player's first drive, or at the end of the reconnaissance laps):
   the field onto its grid slots, the player's car too while driven (the game's phase change places every car not
   lined up, sub_464AE0), then the lights of a standing start or the formation, "Begin Formation Lap" with Recon Timer
   (sub_464AE0, phase 3). */
/* The player's car put on its grid slot (multiplayer: getting in before the green, the cars being on the grid from the
   race's loading in the game; or the server's grid changing the slot of a car already there): the placing of
   race_procedure_begin below, a car the AI drives given back to the AI on its slot, waiting for the green. */
static void place_on_grid(void) {
    float pos[3], yaw = 0;
    int was_ai = pl_ai();
    if (!g_driving || !track_grid(g_weekend.grid_slot, pos, &yaw)) return;
    if (was_ai) ai_drop();
    phys_place_aiw(pos, yaw, spin_front_z(0));
    crash_reset();
    g_in_pits = 0;
    g_garage4 = 0;
    g_pit_mark = 0;
    g_pit_wp = -1;
    g_worker.state = 0;
    crew_placed();
    phys_set_pit_lane(0);
    refresh_pose();
    g_eye_valid = 0;
    if (was_ai && ai_player_take(g_pit_state, g_pl_approach, 0, g_clock, 1)) {
        ai_player_lap(g_lap, -1.0f);
        ai_player_to_slot();
        refresh_pose();
        ai_note("aitoggle: placed on the grid, still the AI's");
    }
}

static void race_procedure_begin(void) {
    float pos[3], yaw = 0;
    /* The AI driving the player's car keeps it: the game's phase change places every car with its type kept and its
       AI's state 0 (sub_464AE0, sub_47FA60, sub_4304B0). The port gives the full model back first (the field's start
       makes the session's bots again, ai_start, from the player's car as it is), places it, then the AI takes it again,
       waiting on its slot for the green (state 0); no message, no reset of the force feedback (the type never changed).
       Until 18 November 2026 the car stayed the player's from here (and the field's start kept the AI's copy as the
       player's car). */
    int was_ai = pl_ai();
    if (was_ai) ai_drop();
    start_field(1);
    if (g_driving && track_grid(g_weekend.grid_slot, pos, &yaw)) {
        phys_place_aiw(pos, yaw, spin_front_z(0));
        crash_reset();
        g_in_pits = 0;
        /* Placed on its slot (sub_47FA60 -> sub_55E1A0): the stop's state 0, the lane worker of the getting in hidden.
           Until 22 November 2026 the port left him standing in the lane for the whole race, until the car's first exit
           from the lane. */
        g_garage4 = 0;
        g_pit_mark = 0;
        g_pit_wp = -1;
        g_worker.state = 0;
        crew_placed();
        phys_set_pit_lane(0);
        refresh_pose();
        g_eye_valid = 0;
    }
    if (was_ai && g_driving && ai_player_take(g_pit_state, g_pl_approach, 0, g_clock, 1)) {
        ai_player_lap(g_lap, -1.0f);
        ai_player_to_slot();
        refresh_pose();
        ai_note("aitoggle: placed for the start, still the AI's");
    }
    g_race_started = 1;
    g_formation_t0 = g_clock;
    g_still_since = g_roll_green = -1.0f;
    if (walkthrough()) {
        /* Phase 2 first (spec_mods_seuls 5): its end goes on below (procedure_go). */
        g_walk_on = 1;
        g_walk_cam = 0;
        g_walk_t0 = g_clock;
        g_walk_end = g_clock + 300.0f;
        ai_note("phase 2: the pre-race presentation");
        return;
    }
    procedure_go();
}

/* The procedure after phase 2 (or without it): the formation (phase 3) or the lights (phase 4), the hostesses taken away
   (sub_464AE0, phase above 2). */
static void procedure_go(void) {
    /* The change of phase (sub_464AE0): the steward's +229 down; the first frame of the formation or of the lights gives
       the starting view back (start_update, phase2_view). */
    g_walk_cam = 0;
    girls_remove();
    g_formation_t0 = g_clock;
    g_still_since = g_roll_green = -1.0f;
    if (g_start_mode == START_STANDING) {
        /* A client waits for the server's launch (net_follow). */
        if (g_net_mode != 2 || (g_nc_on && g_nc.lights_t0 >= 0)) start_lights();
    } else {
        /* Formation: FormationSpeedKPH and RollingStartLoc. */
        int loc = (int)scoring("RollingStartLoc", 0);
        g_form_vf = formation_vf();
        ai_form_begin(g_start_mode == START_FORMATION ? 1 : 2, g_form_vf, race_pit_vp(), loc, g_weekend.grid_slot,
                      g_clock);
        phase_engines();
        if (settings_value("Recon Timer", 1.0f) > 0.5f) say(lang_tr("Begin Formation Lap"));
    }
}

static void rp_instant_end(void);

/* The player's car reset with the first argument 0 (sub_480D90 -> sub_590210; the return to the monitor, sub_4BC7C0, and
   the getting in, sub_4BC3B0): its message class 1, sub-type 8, kept by the replay with the reset's clock as its payload,
   is handled at once by the frame's pass over the messages (sub_463F90 -> sub_492E30 -> sub_491C60 -> sub_58FEB0), as a
   replay reads it back: the body's full repair (sub_58D010, type 2: every vertex at its rest place), its hull with it, in
   each list that holds an operation, and the HUD's eight places at 0 (spec_deformation 5). Until 28 November 2026 the
   port kept the dents at the monitor and only a replay of the return trimmed them, the reading of 23 November having
   taken the message for a replay's only and the types 1 and 2 the one for the other. */
static void body_reset(const char *why) {
    char line[200];
    int before = phys_dent_off();
    if (rp_rec_live() && rp_rec_slot(0) >= 0) replay_body_reset(g_clock, rp_rec_slot(0));
    phys_dent_clock(g_clock);
    phys_body_reset();
    /* Its operation to the drawing's queue now (dents_frame draws it from the next frame), the steps' way. */
    dents_take();
    memset(g_zone_dent, 0, sizeof(g_zone_dent));
    snprintf(line, sizeof(line), "body reset (%s; class 1, 8) at %.2f s: %d vertices of the hull off their rest places before, %d after", why,
             (double)g_clock, before, phys_dent_off());
    glview_log(line);
}

void race_start_drive(void) {
    if (g_active && (g_rp_replay_mode || g_no_player)) return;
    if (g_active) {
        /* Getting in (sub_4BC3B0 -> sub_44AD50) ends an instant replay still playing at the monitor (Auto Monitor
           Replay's, the tape delay): the camera of its start back, no bars (sub_437960 with 0).
           Until 24 November 2026 the port kept it and the car came out in the replay. */
        if (g_rp_instant) {
            rp_instant_end();
            glview_log("replay: the monitor's instant replay ended by getting in");
        }
        /* Getting in prepares the car again (sub_4BC3B0 -> sub_480D90 with 0): its message of the reset, the body's full
           repair (a car already reset at the monitor keeps its rest; a list without an operation takes none). */
        body_reset("getting in");
        g_driving = 1;
        g_seat[0] = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, settings_value("Seat Adjustment Aft", 0)));
        g_seat[1] = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, settings_value("Seat Adjustment Up", 0)));
        g_mir_adj[0] = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, settings_value("Mirror Adjustment Horizontal", 0)));
        g_mir_adj[1] = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, settings_value("Mirror Adjustment Vertical", 0)));
        g_simlog_step = 0;
        /* Force feedback: the passage to real time (devices enumerated again after a change of its options). */
        ffb_session_drive();
        if (replay_recording() && !g_rp_said) {
            /* Once per session, getting in: the key of the Instant Replay command (spec_replay 5.1). */
            char key[48], line[96];
            controls_binding_text(CTL_INSTANT_REPLAY, key, sizeof(key));
            snprintf(line, sizeof(line), "%s %s", lang_tr("Instant Replay:"), lang_tr(key));
            say(line);
            g_rp_said = 1;
        }
        apply_starting_view();
        {
            /* Getting in (sub_4BC3B0): in the lane the worker holds the car (state 1); then his place. */
            g_worker.state = g_in_pits ? 1 : 0;
            g_worker.clock = 0;
            worker_place();
        }
        g_eye_valid = 0;
        g_sound_start = 1;
        sound_car_mode(SOUND_CAR_DRIVING);
        /* Getting in, the game builds the waypoints' speed profile again for the player's vehicle (reference mode):
           Brake Help reads it (spec_aides 4.1), with the car as it now is (setup, fuel, tyres). */
        ai_brake_help_build();
        /* The monitor watches the garage. Driving a race moves the field onto its grid slots, then the lights.
           Leaving the car (escape, reset) reloads only the player: the field is not recalled. A race with reconnaissance
           laps keeps the player's car in its garage: the procedure starts at their end (recon_step). */
        {
            /* AI Controls Driver (PLR [ DRIVER ], a bit per driver of the car, 2 by default) and Starting Driver: the
               starting driver's bit set, the AI drives the car from the moment it is prepared (sub_480D90; only its type
               changes, sub_59F670: no message, no reset of the force feedback, no reset of its AI: the placement's
               state 0 becomes the race's 6 where the car stands, sub_427C00). The game prepares the car when the player
               gets in, before the start's procedure places it (a race: on its slot, waiting, below). */
            int drv = (int)settings_value("Starting Driver", 0.0f), bits = (int)settings_value("AI Controls Driver", 2.0f);
            /* The starting driver at the wheel (sub_480D90; a number past the car's drivers keeps the first, port's
               reading), the menu's DRIVER line on him. */
            g_driver_cur = drv >= 0 && drv < g_driver_n ? drv : 0;
            g_pl[PL_DRIVER].option = g_pl[PL_DRIVER].posed = g_driver_cur;
            /* (A multiplayer client only with the server's Allow AI Toggle, as the command, spec_multijoueur 8.7.) */
            if (drv >= 0 && drv < 31 && ((bits >> drv) & 1) && !pl_ai() && net_ai_toggle_ok() &&
                ai_player_take(g_pit_state, g_pl_approach, 0, g_clock, 0))
                ai_player_lap(g_lap, -1.0f);
            /* Getting in (sub_4BC3B0 -> sub_595480 with 0): a car the AI drives starts with the AI's own starter (its
               engine stopped in the garage cranks StarterTiming, sounds 52 then 53). Until 18 November 2026 the AI got
               the car with its engine stopped and nothing started it: the car stood in its garage for good. */
            if (pl_ai()) ai_player_starter();
            /* Then, outside a race's phases 2 to 4 (sub_4BC3B0, with the starter above), a car the player drives in the
               pit lane without a pit limiter is told the lane's limit (say_pit_speed_limit). */
            {
                int ph = game_phase();
                if (!(race_session_is_race() && ph >= 2 && ph <= 4) && g_in_pits && !pl_ai() && !phys_has_speed_limiter())
                    say_pit_speed_limit();
            }
        }
        if (race_session_is_race() && g_recon != 1 && g_recon != 2) {
            /* In multiplayer the start runs on the session's clock whoever is in his car (net_host_rule, net_follow):
               getting in before the green puts the car on its grid slot, the cars being on the grid from the race's
               loading in the game (sub_489470, sub_464AE0's placings). */
            if (!g_net_mode) {
                if (!g_race_started) race_procedure_begin();
            } else if (!g_green) {
                place_on_grid();
            }
        }
    }
}

/* Back to the monitor (sub_4BC7C0 as a landmark, spec_menus_seance_options 2.9): the car is reloaded (repaired,
   refuelled, fresh tyres) in the garage; in a race after the green that is retiring; in a race before the green the
   session is closed (results, replay) and the race starts again (the game's further condition, dword_7531F4, is not
   identified: not tested). */
void race_stop_drive(void) {
    g_exit_menu = 0;
    g_mon_t0 = -1.0f;
    /* With reconnaissance laps the race is not started again (sub_4BC7C0 reads Reconnaissance): the car goes back to its
       garage, the session goes on. */
    if (g_active && !g_rp_replay_mode && race_session_is_race() && g_race_started && !g_green && !g_recon && !g_net_mode) {
        snprintf(g_restart_note, sizeof(g_restart_note), "monitor before the green at %.1f s", g_clock);
        restart_race();
        return;
    }
    if (g_active && race_session_is_race() && g_green && !g_done) take_flag("Retired");
    /* Back at the monitor the delayed vehicles' graphics are loaded (sub_4BC7C0 -> sub_481640). */
    delayed_graphics_load("back at the monitor");
    /* Back in the garage from the track: a pit stop in the results. */
    if (g_active && g_driving && g_left_garage) results_pit(0);
    g_driving = 0;
    g_eye_valid = 0;
    g_view_valid = 0;
    sound_car_mode(SOUND_CAR_MONITOR);
    if (g_active) {
        /* The car reloaded in its garage (sub_4BC7C0 -> sub_480D90 with 0, to_start), its body repaired by the reset's
           message (body_reset): back at the monitor the car is whole, as the real game shows it. */
        to_start();
        body_reset("back to the monitor");
        /* sub_4BC7C0 -> sub_54A620: every voice and stream stopped (a skid, a scrape, the spotter's phrase); then only what
           the cars still ask sounds. Until 18 November 2026 the port kept them, and the player's car kept asking its
           last tyre sounds from the monitor (its wheels' copy was not reset with the car). */
        sound_stop_all();
        g_lap_start = -1.0f;
        /* Auto Monitor Replay (spec_replay 11): an instant replay of the last seconds at the monitor. */
        if (!g_rp_replay_mode && settings_value("Auto Monitor Replay", 1) > 0.5f) g_rp_monitor_req = 1;
    }
}

int race_driving(void) {
    return g_driving;
}

/* Non-race sessions open at 30 s and take the chequered flag at 30 s + their length; each car then finishes at
   its next line crossing. A timed race runs its length from the green. */
static void session_clock(float dt) {
    const Session *s = session();
    g_clock += dt;
    g_cin_dt = dt;
    /* A test day is green from the start and never ends; practice, qualifying and warm-up go green at 30 s and end at
       30 s + their length, without a message either time (sub_488900, spec_seances 3.2). A race's session ends with
       its first flag (phase 8), an AI car's too. */
    if (s->kind != SES_RACE) {
        if (!g_green && (s->kind == SES_TEST || g_clock >= GREEN_DELAY)) go_green();
        if (!g_over && s->kind != SES_TEST && s->seconds > 0 && g_clock >= GREEN_DELAY + s->seconds) g_over = 1;
    } else if (!g_over && ai_checkered()) {
        g_over = 1;
    }
    /* The winner's flag starts the classification (the first flag of a race, sub_4BD950). */
    if (s->kind == SES_RACE && !g_cls_seen && (g_checkered || ai_checkered())) {
        g_cls_seen = 1;
        ov_post(18);
    }
    ov_laps();
    ov_step(dt);
    gap_poll();
    if (g_message_time > 0) g_message_time -= dt;
}

/* The pit exit's light (sub_487B50, spec_drapeaux_joueur 3.13), whatever Flag Rules: a test day open; practice,
   qualifying and warm-up red until the green and again once the session is over; a race red until, after the green,
   every car stands in the pit lane, or 2.5 + 0.4 N s have passed (N the session's cars) and a car has a lap or is past
   the first sector line in a lap it opened; it then stays open. The port has no reconnaissance laps (their own
   opening of the light, Reconnaissance 0 by default, spec_formation 3.2). */
static int pit_exit_open(void) {
    const Session *s;
    if (!g_active || !g_session_count) return 1;
    s = session();
    if (s->kind == SES_TEST) return 1;
    if (s->kind != SES_RACE) return g_green && !g_over;
    /* The reconnaissance laps: open from their start until Recon Pit Open seconds later (sub_488900, phase 1). */
    if (g_recon == 2) return g_clock <= g_recon_t0 + recon_option("Recon Pit Open", 300.0f);
    return g_exit_green;
}

static void exit_light_step(void) {
    int i, n = ai_count(), cars = 1, lane = g_in_pits || !g_driving, run;
    AiScore me;
    if (!race_session_is_race() || g_exit_green || !g_green) return;
    player_score(&me);
    run = g_lap > 0 || (me.mark != 0 && me.tsec != 0);
    for (i = 0; i < n; i++) {
        AiScore c;
        int laps = 0;
        float best, prog, spd;
        if (!ai_present(i)) continue;
        cars++;
        ai_timing(i, &laps, &best, &prog, &spd);
        ai_score(i, &c);
        if (laps > 0 || (c.mark != 0 && c.tsec != 0)) run = 1;
        if (!ai_in_lane(i)) lane = 0;
    }
    if (lane || (g_clock >= g_green_time + 2.5f + 0.4f * (float)cars && run)) g_exit_green = 1;
}

/* "Time Remaining: h:mm:ss" (spec_seances 4.6): a timed race at the green (phases 5 to 7), r the seconds left rounded;
   at 60, 300, 600 and 1800 s, and at each multiple of Race Timer (PLR, seconds, 0 off; 3600 in the player's file, the
   key's own default not read: M), posted again at each frame of that second (level 3). */
static void time_remaining(void) {
    const Session *s;
    static int said = -1;
    int r, rt, ph;
    char text[48];
    if (!g_session_count || !race_session_is_race()) return;
    s = session();
    ph = game_phase();
    if (s->seconds <= 0 || !g_green || ph < 5 || ph > 7) return;
    r = (int)(CLK24(g_green_time + s->seconds - g_clock) + 0.5f);
    rt = (int)settings_value("Race Timer", 3600);
    if (r < 0 || !(r == 60 || r == 300 || r == 600 || r == 1800 || (rt > 0 && r % rt == 0))) return;
    snprintf(text, sizeof(text), "%s %d:%02d:%02d", lang_tr("Time Remaining:"), r / 3600, r / 60 % 60, r % 60); /* sub_488900 */
    hud_message(text, 3);
    if (r != said) {
        int n = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "msg: %s (t %.2f s)\n", text, g_clock);
        if (n > 0 && g_msg_notes_len + n < (int)sizeof(g_msg_notes)) g_msg_notes_len += n;
        else g_msg_notes[g_msg_notes_len] = 0;
        said = r;
    }
}

/* The AI form drift reads each car's place in the same order as the monitor. */
static void push_field_order(void) {
    RaceStanding st[race_field_n()];
    int cars = ai_count(), place[cars > 0 ? cars : 1];
    int n = race_standings(st, race_field_n()), i;
    memset(place, 0, sizeof(place));
    for (i = 0; i < n; i++) {
        if (st[i].ai >= 0 && st[i].ai < cars) place[st[i].ai] = i + 1;
    }
    ai_set_order(race_session_is_race(), place, cars, n);
}

/* Lights, race length and the flag, as the AI needs them. */
static void push_race_control(void) {
    AiRace r;
    const Session *s = session();
    r.race = race_session_is_race();
    r.lights_t0 = (!g_green && g_lights_t0 >= 0) ? g_lights_t0 : -1.0f;
    r.laps = r.race ? laps_total() : 0;
    r.end_clock = (r.race && s->seconds > 0 && g_green) ? g_green_time + s->seconds : -1.0f;
    r.checkered = g_checkered;
    r.player_grid = r.race ? g_weekend.grid_slot : -1;
    r.qualifying = g_session_count > 0 && s->kind == SES_QUALIFY;
    r.kind = g_session_count > 0 ? s->kind : SES_TEST;
    if (!r.race) r.laps = s->laps;
    r.t_start = r.race ? (g_green ? g_green_time : -1.0f) : GREEN_DELAY;
    r.t_end = r.race ? r.end_clock : (s->seconds > 0 ? GREEN_DELAY + s->seconds : -1.0f);
    r.non_leader_laps = (int)scoring("TimedRaceNonLeaderLaps", 2);
    r.player_laps = g_lap;
    r.flag_rules = flag_rules();
    r.phase = game_phase();
    r.form_type = !r.race ? 0 : g_start_mode == START_FORMATION ? 1 : g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING ? 2 : 0;
    r.player_status = g_finish_status;
    /* The player's car's stop and fuel for the AI cars of its pit (sub_4314E0 walks every car, the player's included). */
    r.player_stop = stop_state();
    r.player_fuel = phys_fuel();
    r.player_in_pits = g_in_pits;
    ai_set_race(&r);
}

static void dents_take(void);
/* The field runs on the session clock, including while the player watches from the garage. The player's car is given
   while he drives, the pit lane and his garage included (the game's pack and lane register see him there, spec_peloton2
   9; push_race_control tells the AI he is in the pits); a car at the monitor is not. Until 23 November 2026 it was given
   only out of the pits, and the lane's AI cars drove into the human player. */
static void step_field(float dt) {
    const float *who = g_driving ? g_pos : 0;
    push_field_order();
    push_race_control();
    {
        float x[3];
        if (g_driving) player_place(x);
        ai_player_timing(g_driving ? g_pos : 0, g_driving ? x : 0, g_driving ? g_trig_step : 0);
    }
    /* The time of the field's dents (spec_deformation: the body orders its operations by it). */
    phys_dent_clock(g_clock);
    ai_update(dt, race_session_is_race() ? g_green : 1, race_pit_vp(), g_clock, who, who ? phys_speed() : 0, pit_exit_open());
    /* Every car's operations of the step: the replay's messages, the drawing's (dents_frame). */
    dents_take();
    /* ~Standing Water: the water the wheels of the step threw out leaves their ponds (every car's steps done: no worker
       runs, and no pass of this step read the change). */
    if (water_present()) {
        uint64_t t0 = prof_now();
        int n = water_dry_apply();
        if (n > 0) water_cost_add(WATER_COST_DRY, prof_now() - t0, (unsigned)n);
        t0 = prof_now();
        n = water_eject_apply();
        water_cost_add(WATER_COST_WHEELS, prof_now() - t0, (unsigned)n);
    }
}

/* The glance angles (spec_reglages C.2), every update. On the nosecam, cockpit and TV cockpit the targets are
   pitch = Look Up/Down Angle x (Up - Down), heading = Exaggerate Yaw x Y + Glance Angle x (Right - Left) +
   Lookahead Angle x s, roll = Leanahead Angle x s + Look Roll Angle x (Roll Right - Roll Left), s the watched car's
   steering (-1 left .. 1 right); 0 on the other cameras. Each angle moves toward its target at Glance Rate rad/s at
   most, without a spring. Y: the slip angle b of the car's velocity (to the left of the nose +) as a tent, b up
   to 10 degrees, back to 0 at 180, faded out under 10 m/s. */
static void glance_step(float dt) {
    int cam = view_cam(), k;
    float tgt[3] = {0, 0, 0}, rate = settings_value("Glance Rate", 7.0f) * dt;
    if (g_camera != CAM_TRACKSIDE && (cam == CAM_NOSE || cam == CAM_COCKPIT || cam == CAM_TV_COCKPIT)) {
        float s = g_follow_ai >= 0 ? car_ai_steer_input(g_follow_ai) : (g_driving ? g_steer_input : 0);
        float e = settings_value("Exaggerate Yaw", 0.2f), pos[3], rot[9], vel[3];
        s = sim_fmaxf(-1.0f, sim_fminf(1.0f, s));
        tgt[0] = settings_value("Look Up/Down Angle", 0.4f) * (g_look_cmd[2] - g_look_cmd[3]);
        tgt[1] = settings_value("Glance Angle", 0.75f) * (g_look_cmd[1] - g_look_cmd[0]) + settings_value("Lookahead Angle", 0) * s;
        tgt[2] = settings_value("Leanahead Angle", 0) * s + settings_value("Look Roll Angle", 0.75f) * (g_look_cmd[5] - g_look_cmd[4]);
        if (e != 0 && (g_follow_ai >= 0 ? car_ai_rival(g_follow_ai, pos, rot, vel) : (phys_body(pos, rot, vel), 1))) {
            float ux = vel[0] * rot[0] + vel[1] * rot[1] + vel[2] * rot[2];
            float uz = vel[0] * rot[6] + vel[1] * rot[7] + vel[2] * rot[8];
            float b = sim_atan2f(ux, -uz), g, vh = sqrtf(ux * ux + uz * uz);
            if (b > 0.175f) g = (3.14159265f - b) * 0.0589902f;
            else if (b < -0.175f) g = (-3.14159265f - b) * 0.0589902f;
            else g = b;
            tgt[1] += e * g * sim_fminf(1.0f, vh / 10.0f);
        }
    }
    for (k = 0; k < 3; k++) g_glance[k] += sim_fmaxf(-rate, sim_fminf(rate, tgt[k] - g_glance[k]));
}

/* The current view's own motion: track camera choice and aim on the frame's game time dt (dt_s, dbl_9D5C78), swingman
   orbit, attached camera smoothing and the glances on its real time real (dt_r, dbl_9D5C70: the vehicle's cameras'
   update sub_43D170 and the glances sub_4390B0 take that one; spec_cameras 4.3, 8, spec_reglages C 2.1). */
static void cameras_step(float dt, float real) {
    g_frame_time += fabsf(dt);
    glance_step(real);
    if (g_camera == CAM_TRACKSIDE) {
        trackside_step(dt);
    } else if (view_cam() == CAM_SWINGMAN) {
        swingman_step(real);
    } else {
        attached_step(real);
    }
}

/* The frame's real time for the cameras when a test steps by a fixed count ("steps=N": the frames' own N/60 s, as
   race_commands_frame takes them), 0 to measure it (race_test_camera_frame). */
static float g_cam_real_fixed;

void race_test_camera_frame(float real) {
    g_cam_real_fixed = real;
}

/* A step's time for the cameras: the game moves them once a frame (cameras_frame), never inside its steps. */
static void cameras_pending(float dt) {
    g_cam_pending += dt;
}

/* While a replay plays, the track's cameras move by the replay's own time (sub_43ACC0: dt_s is the replay's step, its
   size for the path and the zoom, signed for the aim, backward while rewinding): the replay clock's change since before.
   Until 18 November 2026 the port gave them the real step, whatever the replay's speed or way. */
static void cameras_replay_pending(double before) {
    g_cam_pending += (float)(replay_time() - before);
}

/* The lead of the followed car's drawn pose past the state of its steps: the frame's (race_set_display_lead) when the
   drawing carries it to the frame's clock (car_ai_pose, player_shown), 0 for a replayed pose (drawn as the replay has
   it). */
static float follow_lead(void) {
    ReplayView v;
    return rp_view(g_follow_ai >= 0 ? g_follow_ai : -1, &v) ? 0.0f : g_shown_lead;
}

/* The game's camera tick (sub_43C7B0, called by sub_463F90 once a frame): after the frame's steps and after every vehicle
   is posed at the frame's game clock (sub_4420A0, sub_5A6500), before the effects and the views. The view reads the
   watched car where it is drawn: its graphics pose (vehicle + 0xAB4: the trackside aim sub_5882E0 and choice sub_43B2B0,
   the vehicle's cameras sub_588980 and sub_58E2B0). The track's cameras move by the frame's game time (dbl_9D5C78; the
   replay's while one plays): here the time the steps covered since the last tick plus the change of the drawn pose's
   lead, i.e. the change of the drawn clock, 0.5 s at most as the game's frame. The vehicle's cameras and the glances move
   by the frame's real time (dbl_9D5C70, measured between two ticks). Until 18 November 2026 the port moved its cameras at
   each step of 1/60 s, on the pose of the step, while 8081e3e drew the cars at the frame's clock: a camera following a
   car held still between two steps while the car went on, and the car shook in the picture. */
/* Forced Driving View, each frame (sub_43C3C0): in multiplayer, the player driving his own car (not the AI) and the
   view on it, a camera the server's rule does not allow is replaced by the starting view under the rule (sub_43B6A0)
   and "Forced Driving View:" with the views it allows is said: 1 the TV cockpit, the nosecam or the cockpit; 2 the
   nosecam or the cockpit (from the TV cockpit with the cockpit as starting view, the nosecam); 3 the cockpit; 4 the
   track's cameras only. */
static void forced_view_frame(void) {
    int f = g_net_forced_view, bad = 0;
    char text[128];
    if (!g_active || !g_net_mode || f <= 0 || !g_driving || pl_ai() || g_spectator || g_rp_replay_mode) return;
    if (f == 1) bad = !(g_camera == CAM_COCKPIT || g_camera == CAM_NOSE || g_camera == CAM_TV_COCKPIT);
    else if (f == 2) bad = !(g_camera == CAM_COCKPIT || g_camera == CAM_NOSE);
    else if (f == 3) bad = g_camera != CAM_COCKPIT;
    else if (f == 4) bad = g_camera != CAM_TRACKSIDE && g_tcam_count > 0;
    if (!bad) return;
    if (f == 2 && g_camera == CAM_TV_COCKPIT && (int)settings_value("Starting View", 1) == 1) {
        g_drive_k = 0;
        g_vcam = CAM_NOSE;
        g_camera = CAM_NOSE;
    } else {
        apply_starting_view();
    }
    snprintf(text, sizeof(text), "%s ", lang_tr("Forced Driving View:"));
    if (f == 1) snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s, ", lang_tr("TV Cockpit"));
    if (f == 1 || f == 2) snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s, ", lang_tr("Nose"));
    if (f >= 1 && f <= 3) snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s", lang_tr("Cockpit"));
    if (f == 4) snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s", lang_tr("Tracking Cameras"));
    say(text);
}

/* The drone camera's frame (port choice ~Drone Camera, drone.h): on the frame's real time (a replay paused or slowed down
   is flown through), after the watched car is posed at the frame's clock; ended when another camera took the view, started
   again when the instant replay's end gave it back. */
static void drone_camera_frame(float real) {
    DroneCar car;
    if (!drone_on()) {
        g_drone = 0;
        if (drone_active()) drone_stop();
        return;
    }
    if (!drone_active()) drone_begin();
    car.id = g_follow_ai + 1;
    memcpy(car.pos, g_fpos, sizeof(car.pos));
    memcpy(car.rot, g_frot, sizeof(car.rot));
    drone_frame(real, &car);
}

static void cameras_frame(void) {
    static uint64_t last_us;
    uint64_t now = thread_now_us();
    float lead, dt, real = g_cam_real_fixed;
    forced_view_frame();
    /* the session's clock of this frame, for the renderer's diagnostic labels (gfx_mark_clock) */
    gfx_mark_clock(race_clock());
    if (real <= 0) real = last_us && now > last_us ? (float)((double)(now - last_us) * 1e-6) : 0.0f;
    last_us = now;
    /* (A tick after a long time without the picture: the vehicle's cameras simply settle.) */
    if (real > 1.0f) real = 1.0f;
    follow_set(!g_driving);
    lead = follow_lead();
    dt = g_cam_pending + (lead - g_cam_lead);
    /* A lead that falls without a step behind it (a new session, a replay's pose taking over) is no time going back. */
    if (g_cam_pending >= 0 && dt < 0) dt = 0;
    dt = sim_fmaxf(-0.5f, sim_fminf(0.5f, dt));
    g_cam_pending = 0;
    g_cam_lead = lead;
    cameras_step(dt, real);
    drone_camera_frame(real);
}

/* The lead of the drawn clock at the last frame of an instant replay (rp_frame_time; set at its start). */
static float g_rp_frame_lead;

/* An instant replay's time for this frame: the game moves its replay clock once a frame by the frame's time (sub_463F90
   gives sub_4420A0 the replay's clock, dbl_752530, at each frame; spec_cameras 8.4): here the frame's steps of 1/60 s
   plus the change of the drawn clock's lead, 0.5 s at most. Until 18 November 2026 the replay moved at each step of
   1/60 s: past 60 images a second the whole picture moved at 60 Hz. */
static float rp_frame_time(int steps) {
    float dt = (float)steps / 60.0f + (g_shown_lead - g_rp_frame_lead);
    g_rp_frame_lead = g_shown_lead;
    return sim_fmaxf(0.0f, sim_fminf(0.5f, dt));
}

static void rp_file_step(float dt);

static void idle_step(float dt);

/* A frame at the monitor: its steps of 1/60 s (main.c: those of the game's clock, 0 while paused); the monitor's picture
   counts as seen for the frame, whatever the number of steps. */
void race_idle(int steps, int running) {
    int k;
    static uint64_t file_us;
    if (!g_active || (g_driving && !g_rp_replay_mode)) {
        file_us = 0;
        return;
    }
    if (g_rp_replay_mode) {
        /* A file in the studio moves by the frame's time (sub_543810 each frame; only speed 9, the export's, moves by a
           fixed 1/FramesPerSecond), 0.5 s at most, so that it keeps its speed at any frame rate. */
        uint64_t now = thread_now_us();
        float dt = file_us && now > file_us ? (float)((double)(now - file_us) * 1e-6) : 1.0f / 60.0f;
        file_us = now;
        if (running) idle_step(dt > 0.5f ? 0.5f : dt);
    } else if (g_rp_instant) {
        /* The instant replay at the monitor: once a frame, by the frame's time (rp_frame_time). */
        float dt = rp_frame_time(steps);
        file_us = 0;
        if (dt > 0) idle_step(dt);
    } else {
        file_us = 0;
        for (k = 0; k < steps; k++) idle_step(1.0f / 60.0f);
    }
    if (steps > 0) rp_pass();
    if (g_monitor_seen > 0) g_monitor_seen--;
    /* Force feedback at the monitor (spec_pc_entrees 5.7: as in the session, on the watched car), on this thread after
       the frame's steps. */
    ffb_frame();
}

void race_ffb_watch(RaceFfbWatch *out) {
    ReplayView v;
    memset(out, 0, sizeof(*out));
    if (!g_active) return;
    out->session = 1;
    out->hw_plugins = g_hw_plugins;
    out->paused = g_paused || g_rp_instant || g_exit_menu;
    if (g_follow_ai >= 0) {
        AiDash dash;
        out->steer = car_ai_steer_input(g_follow_ai);
        out->brake = car_ai_brake(g_follow_ai);
        /* its wheels as the game's effects read them on the vehicle watched (sub_4AA060): rotation, contact, ground */
        out->wheels = ai_ffb_wheels(g_follow_ai, out->wheel, out->contact, out->surface);
        if (ai_dash(g_follow_ai, &dash)) {
            out->rpm = dash.rpm;
            out->rpm_max = dash.rev_limit;
            out->engine = dash.rpm / 9.5492966f;
        }
        return;
    }
    if (rp_view(-1, &v)) {
        int k;
        out->steer = v.steer;
        out->brake = v.brake;
        out->engine = v.engine;
        out->rpm = v.engine * 9.5492966f;
        out->rpm_max = phys_rev_limit();
        for (k = 0; k < 4; k++) out->wheel[k] = v.wheel[k];
        return;
    }
    out->rpm = phys_rpm();
    out->rpm_max = phys_rev_limit();
    out->steer = phys_steer_fraction();
    out->brake = phys_brake_input();
    if (g_rp_replay_mode || g_rp_instant) return;
    if (pl_ai()) {
        /* The AI drives the car: no driving force, only Mimic toward the AI's steering command (spec_pc_entrees 5.7). */
        out->steer = ai_player_steer_input();
        out->brake = ai_player_brake();
        return;
    }
    /* Autopit driving the car down the pit lane takes it out of the player's hands (M: the game's aid flag). */
    if (g_in_pits && phys_aid_level(PHYS_AID_AUTOPIT) > 0) return;
    out->own = 1;
    out->parked = !g_driving;
}

static int rp_monitor_frame(float dt);

static void idle_step(float dt) {
    if (g_active && g_rp_replay_mode) {
        /* A .Vcr played back: the session is a stage, frozen; only the replay moves. */
        rp_file_step(dt);
        return;
    }
    if (g_active && rp_monitor_frame(dt)) return;
    if (g_active && !g_driving) {
        session_clock(dt);
        weather_step(dt);
        /* The race starts whether the player is in the car or at the monitor. Before 12 November (afternoon) the lights and
           the rolling green only ran while the player drove: leaving the car during the formation froze it. */
        start_update();
        steward_update(dt);
        step_field(dt);
        fx_record();
        objects_step(dt);
        track_animate(dt);
        fx_frame(dt, g_clock);
        if (g_monitor_seen) {
            follow_set(1);
            cameras_pending(dt);
        }
        car_sound(dt);
    }
}

/* A car one lap down (its laps two short of the player's new count) whose next crossing, its last one plus its last
   lap, comes within p seconds of the player's flag (sub_46A5C0, spec_penalites 6.3). */
static int pen_lapped_within(float p) {
    int i, n = ai_count();
    for (i = 0; i < n; i++) {
        const ResultsLap *laps;
        int laps_i = 0, nl;
        float best, prog, spd, next;
        if (!ai_present(i)) continue;
        ai_timing(i, &laps_i, &best, &prog, &spd);
        if (laps_i != g_lap - 2) continue;
        nl = results_laps(ai_slot(i), &laps);
        if (nl < 1 || !(laps[nl - 1].time > 0) || laps[nl - 1].et < 0) continue;
        next = laps[nl - 1].et + 2.0f * laps[nl - 1].time;
        if (next > 0 && next <= CLK24(g_clock + p)) return 1;
    }
    return 0;
}

/* A race's counted crossing (sub_46A5C0, spec_penalites 6.1, 6.3): out of the caution queue (now and at the last
   crossing), each penalty loses a lap ("Warning: One Lap To Serve ... Penalty" with one left out of the lane); none
   left, or one left out of the lane: disqualified, "Ignored Stop/Go Penalty". At the flag each penalty still owed adds
   its seconds + 25 to the race time, and a lap less when a car a lap down crosses within that time. */
static void pen_line(void) {
    int k;
    for (k = 0; k < g_pen_n; k++) {
        Penalty *p = &g_pen[k];
        if (!g_pen_queued && g_yinfo_status != 10) {
            if (p->laps != 0 && (p->laps != 1 || g_in_pits)) {
                p->laps--;
                if (p->laps == 1 && !g_in_pits) {
                    if (p->type == PEN_DRIVE_THROUGH) warn("One Lap To Serve Drive-Thru Penalty");
                    else if (p->type == PEN_STOP_GO) warn("One Lap To Serve Stop/Go Penalty");
                }
            } else {
                disqualify("Ignored Stop/Go Penalty");
                p->laps = 0;
            }
        }
        if (g_finish_status != 0) {
            char text[160];
            int add = p->secs + 25;
            g_finish_t += (float)add;
            if (pen_lapped_within((float)add)) {
                g_lap--;
                snprintf(text, sizeof(text),
                         "finished before serving penalty, subtracted 1 lap and adjusted totalET because lapped vehicle within %d seconds was detected", add);
            } else {
                snprintf(text, sizeof(text), "finished before serving penalty, added %d seconds to totalET", add);
            }
            pen_log(text);
        }
    }
    g_pen_queued = g_yinfo_status == 10;
}

/* No other car of the session (retired and disqualified ones too) has as many laps as the player: the player leads. */
static int player_leads(void) {
    int i, n = ai_count();
    for (i = 0; i < n; i++) {
        int laps = 0;
        float best, prog, spd;
        if (!ai_present(i)) continue;
        ai_timing(i, &laps, &best, &prog, &spd);
        if (laps >= g_lap) return 0;
    }
    return 1;
}

/* The player's car is finished for the session (status 1), without a message: hors course the end of the time or of the
   lap allowance (sub_46A350, spec_seances 3.3). The session itself goes on. */
static void finish_quiet(void) {
    car_done(1, 0);
}

/* A counted crossing of the line (sub_46A5C0, spec_seances 3.3, 4.3; spec_penalites 6). Outside a race every crossing
   counts a lap, the lap out of the pits too (untimed); a race counts once the car is past sector 1 since the green
   (from a grid slot before the line the first lap ends a lap later). Crossings count for a car neither finished nor
   disqualified, a finished car still in qualifying. */
/* A crossing of the line in sector order; tc its time (the step instant less the part of the tick before the line,
   sub_595580): the lap's time is tc less the lap's float start, at 53 bits, the next lap's start tc's float
   (sub_46C6F0). */
static void finish_lap(double tc) {
    const Session *s = session();
    float t = tc - g_lap_start;
    int race = s->kind == SES_RACE, qual = s->kind == SES_QUALIFY, counted, timed, added = 0;
    int warn_bits = (int)settings_value("One Lap To Go Warning", 1);
    if (g_finish_status != 0 && !(qual && g_finish_status == 1)) return;
    counted = !race || g_s1_seen;
    g_s1_seen |= 2;
    g_left_garage = 1;
    /* A lap spoiled by a cut (or the pits entered outside a race) counts but has no time (spec_penalites 3.2); the lap
       out of the pits has none either. */
    timed = counted && g_lap_start >= 0 && t > 0 && !g_lap_spoiled;
    g_lap_spoiled = 0;
    if (counted) {
        float cap = phys_fuel_capacity();
        results_cross(0, 0, g_clock, tc, timed ? t : -1.0f, cap > 0 ? phys_fuel() / cap : 0, race_place());
        /* The lap's control and aids (spec_controle_ia 3.4), then a new word for the next lap. */
        results_lap_control(0, g_ctl_word);
    }
    g_ctl_word = 0;
    if (counted) {
        if (timed) {
            g_last_lap = t;
            g_split_now[0] = t;
            {
                /* The career's gain of a timed lap (sub_46EE20, apps.c), with the reference lap time of this crossing. */
                float T = ai_ref_lap();
                g_timed_laps++;
                if (g_timed_n > 0 && g_timed_T[g_timed_n - 1] == T) g_timed_k[g_timed_n - 1]++;
                else if (g_timed_n < 32) {
                    g_timed_T[g_timed_n] = T;
                    g_timed_k[g_timed_n++] = 1;
                } else g_timed_k[31]++;
            }
            if (g_best_lap <= 0 || t < g_best_lap) {
                g_prev_best = g_best_lap;
                g_best_lap = t;
                replay_hotlap(g_lap_start, (float)tc);
                g_best_split[0] = t;
                g_best_split[1] = g_sector[0];
                g_best_split[2] = g_sector[1];
            }
            spotter_player_lap(t, g_sessions[g_session].kind);
        }
        g_lap++;
        if (g_lap_fuel >= 0 && g_lap_fuel > phys_fuel()) g_fuel_per_lap = g_lap_fuel - phys_fuel();
        ai_player_lap(g_lap, g_clock);
    }
    g_lap_fuel = phys_fuel();
    g_lap_start = (float)tc;
    g_line_clock = g_clock;
    g_cur_sector = 0;
    g_sector[0] = g_sector[1] = 0;
    if (!counted || s->kind == SES_TEST) return;
    if (race) {
        float end = s->seconds > 0 ? g_green_time + s->seconds : 3.4e38f;
        int flag = game_phase() == 8;
        /* The caution's laps at the leader's own crossing in the queue (spec_seances 4.4). */
        if (g_yinfo_status == 10 && g_yel >= YEL_PENDING && g_yel <= YEL_LAST && player_leads()) {
            added = caution_laps(g_lap);
            if (g_lap > g_yel_lead_laps) g_yel_lead_laps = g_lap;
        }
        if (!flag) {
            /* After a timed race's end: the leader takes the flag, another car at its TimedRaceNonLeaderLaps-th crossing
               after the end (2 without the key); else the race's laps. */
            int by_time = 0;
            /* The timed race's end against the crossing's float (sub_46A5C0). */
            if ((float)tc >= end) {
                if (player_leads()) by_time = 1;
                else if (++g_after_end >= (int)scoring("TimedRaceNonLeaderLaps", 2)) by_time = 1;
            }
            flag = by_time || (laps_total() > 0 && g_lap >= laps_total());
        }
        if (flag) {
            char name[48], team[8], cls[8], text[192];
            /* The car's flag (sub_46A350): in the queue the player is judged (m = 2), the pit lane's speed too; no
               message. The first flag ends the session (phase 8). */
            if (g_yinfo_status == 10) queue_judge(0, 2);
            speeding_judge();
            g_checkered = 1;
            g_over = 1;
            /* Finished (with No AI Control 0: the AI takes the car, the monitor 5 s later, car_done). */
            car_done(1, 0);
            /* Its finish time the crossing's float less the green's (sub_46A5C0). */
            g_finish_t = (float)tc - g_green_time;
            apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
            snprintf(text, sizeof(text), "Checkered for %s, laps=%d/%d, endET=%f/%f, crossedAfterTime=%d", name, g_lap,
                     laps_total() > 0 ? laps_total() : 2147483647, g_clock, end, g_after_end);
            results_stream("Score", g_clock, text);
        } else if ((warn_bits & 1) && !added && laps_total() > 0 && g_lap == laps_total() - 1) {
            /* One Lap To Go Warning (spec_seances 4.5): bit 1, the race's laps - 1, not when the caution added laps. */
            say(lang_tr("One Lap To Go"));
        }
        pen_line();
        return;
    }
    /* Practice, qualifying, warm-up (spec_seances 3.3, 5). */
    if (g_finish_status == 1) {
        /* A finished car crossing again in qualifying past the allowance, with No AI Control: "<laps> Laps", the
           number then "Laps" through the dictionary ("%d %s", sub_46A5C0 at 0046B3EF; until 27 November 2026 the
           port wrote "Laps" in English); the disqualification looks the reason up whole again. */
        if (qual && s->laps > 0 && g_lap > s->laps && settings_value("No AI Control", 1) > 0.5f) {
            char why[96];
            snprintf(why, sizeof(why), "%d %s", g_lap, lang_tr("Laps"));
            disqualify(why);
        }
        return;
    }
    if ((s->laps > 0 && g_lap >= s->laps) || g_over) finish_quiet();
    if ((s->laps > 0 && g_lap >= s->laps - 1) || g_over) {
        /* Qualifying without No AI Control: the bars close and the monitor comes 5 s later from laps - 1 (sub_4BCE50). */
        if (qual && settings_value("No AI Control", 1) < 0.5f && g_mon_t0 < 0 && g_driving && !g_rp_replay_mode) g_mon_t0 = g_clock;
    } else if ((warn_bits & 5) == 5 && s->laps > 0 && g_lap == s->laps - 2) {
        say(lang_tr("One Lap To Go"));
    }
}

/* ---- Test word "ruletest" (race_test_rules): the steward's rules on the player's car, scripted ---- */
void race_test_rules(int on) {
    g_ruletest = on;
}

/* The player's car put at the waypoint w, lat metres from wp_pos along wp_perp, heading along the track, stopped. */
static void ruletest_place(int w, float lat) {
    TrackPoint p, q;
    float pos[3], yaw = 0;
    if (!track_line(w, &p)) return;
    pos[0] = p.x - p.px * p.dry + p.px * lat;
    pos[1] = p.y - p.py * p.dry + p.py * lat;
    pos[2] = p.z - p.pz * p.dry + p.pz * lat;
    if (p.next >= 0 && track_line(p.next, &q)) yaw = sim_atan2f(-(q.x - p.x), -(q.z - p.z));
    phys_place_aiw(pos, yaw, spin_front_z(0));
    phys_halt();
    refresh_pose();
    g_eye_valid = 0;
}

static void ruletest_step(void) {
    char line[320];
    int step, k, used;
    AiTrackHere h;
    if (!g_ruletest || !race_session_is_race() || !g_green || !g_driving) return;
    step = (int)(CLK24(g_clock - g_green_time) - 5.0f);
    if (step < 1 || step <= g_ruletest_step || step > 9) return;
    g_ruletest_step = step;
    {
        float x[3];
        player_place(x);
        ai_track_here(x, g_pl_score.tsec, &h);
    }
    switch (step) {
    case 1: give_penalty("Test Stop/Go", PEN_STOP_GO, 10, 0); break;
    case 2: give_penalty("Test Drive-Thru", PEN_DRIVE_THROUGH, 0, 0); break;
    case 3: give_penalty("Test Longest Line", PEN_LONGEST_LINE, 0, 0); break;
    case 4: pen_serve(PEN_DRIVE_THROUGH); break;
    case 5: pen_line(); break;
    case 6:
        /* 3 m past the left cut limit (within CrashRecovery's reach, away from the pit lane): a cut starts. */
        if (h.wp >= 0) ruletest_place(h.wp, -(h.cut_l + 3.0f));
        break;
    case 7: {
        /* Back on the track 600 m on: the cut ends, scored on the reference time gained. */
        TrackPoint p;
        int w = h.wp, guard = 0;
        float d = 0;
        while (w >= 0 && d < 600.0f && guard++ < 10000 && track_line(w, &p) && p.next >= 0) {
            TrackPoint q;
            if (!track_line(p.next, &q)) break;
            d += sqrtf((q.x - p.x) * (q.x - p.x) + (q.z - p.z) * (q.z - p.z));
            w = p.next;
        }
        if (w >= 0 && track_line(w, &p)) ruletest_place(w, p.dry);
        break;
    }
    case 8: pen_line(); break;
    case 9:
        /* The flag with penalties owed: one lap left out of the lane disqualifies. */
        g_checkered = 1;
        take_flag("Checkered flag");
        pen_line();
        break;
    }
    used = snprintf(line, sizeof(line), "rules: step %d pens=%d", step, g_pen_n);
    for (k = 0; k < g_pen_n && used < (int)sizeof(line) - 40; k++)
        used += snprintf(line + used, sizeof(line) - (size_t)used, " %s/%d/%d", pen_name(g_pen[k].type), g_pen[k].laps, g_pen[k].secs);
    snprintf(line + used, sizeof(line) - (size_t)used, " status=%d lap=%d cuts=%d cut_on=%d x_lat=%.1f ref=%.2f/%.2f fin=%.1f stopgo=%d",
             g_finish_status, g_lap, g_cuts, g_cut_on, h.lat, h.ref_t, ai_ref_lap(), g_finish_t, g_pl[PL_STOPGO].count);
    say(line);
}

static double g_obj_call_t0;
static void timing(void) {
    /* The lines the car's collision passes met since the last step (spec_collisions_joueur 26: its segments, from the
       CG of the pass before to each feeler's end, against the trigger instances; a line is met when its nose reaches
       it): the player's passes, or the AI's of the player's car while it drives it. Until 23 November 2026 the port
       crossed them with a point 0.5 m above the car's origin, about 2 m behind the nose. The time of each (sub_46C6F0
       -> sub_595580): the instant of the step whose pass met it (the player's: its call's start plus the pass's time
       into it; the AI's: its tick's clock) less the part of that tick before the line. Until 27 November 2026 the port
       took the line at the step's end. */
    double cross[TRIGGER_N];
    int bits, k;
    if (pl_ai()) {
        bits = ai_player_trig_take(cross);
    } else {
        double tin[TRIGGER_N], part[TRIGGER_N];
        bits = phys_trigger_take(tin, part);
        for (k = 0; k < TRIGGER_N; k++) cross[k] = (g_obj_call_t0 + tin[k]) - part[k];
    }
    g_trig_step = bits;
    if (bits & TRIGGER_PITIN) {
        g_in_pits = 1;
        /* Driven by the AI, the pit object's part alone: the messages, the automatic pit menu and the closed lane's
           test are the player's (sub_560290 with the type 0). */
        if (!pl_ai()) pit_lane_in();
        else pit_object_in();
    }
    if (bits & TRIGGER_PITOUT) {
        /* The exit's checks (closed exit, speeding) are for a car that is in the pits (sub_560490 as a landmark): not
           for the car leaving its slot of [ALTGRID] in the lane. */
        int was = g_in_pits;
        g_in_pits = 0;
        g_left_garage = 1;
        /* The limiter's switch stays as it is: nothing in the game turns it off at the exit (sub_56C000 is called only
           by the command, Autopit and the AI's hand-overs), hence the hint of the limiter left on. Until 23 November
           2026 the port switched it off here. */
        if (!pl_ai()) {
            if (was) pit_lane_out();
        } else if (was) {
            /* The AI driving the car out of the pits (sub_560490, type 1): the red light's check, then the pit object. */
            exit_under_red();
            pit_object_out();
        }
    }
    if (bits & (TRIGGER_PITIN | TRIGGER_PITOUT)) phys_set_pit_lane(g_in_pits);
    /* The timing points count in their order only, the line, sector 1, sector 2, the line (spec_classement 3,
       spec_seances 3.3): a crossing out of order (the line from a grid slot behind it, in the pit lane before the first
       sector) is no timing point. */
    if ((bits & TRIGGER_SECTOR1) && g_cur_sector == 0) {
        const Session *s = session();
        g_cur_sector = 1;
        g_s1_seen |= 1;
        if (g_lap_start >= 0) g_split_now[1] = g_sector[0] = cross[1] - g_lap_start;
        if (g_green) results_cross(0, 1, g_clock, cross[1], 0, 0, 0);
        /* A stop/go or a drive-through with one lap left (sub_46A5C0, spec_penalites 6.2). */
        if (!g_in_pits && g_finish_status == 0 && pits_open_player()) {
            int k;
            for (k = 0; k < g_pen_n; k++) {
                if (g_pen[k].type <= PEN_DRIVE_THROUGH && g_pen[k].laps == 1) {
                    say(lang_tr("Enter Pits This Lap To Serve Penalty"));
                    break;
                }
            }
        }
        /* The qualifying's allowance (spec_seances 5): in its last lap, at each sector line, with No AI Control. */
        if (g_green && s->kind == SES_QUALIFY && s->laps > 0 && g_lap == s->laps - 1 && settings_value("No AI Control", 1) > 0.5f)
            say(lang_tr("Enter Pits To Avoid Exceeding Lap Allowance"));
    }
    if ((bits & TRIGGER_SECTOR2) && g_cur_sector == 1) {
        const Session *s = session();
        g_cur_sector = 2;
        if (g_lap_start >= 0) g_split_now[2] = g_sector[1] = cross[2] - g_lap_start;
        if (g_green) results_cross(0, 2, g_clock, cross[2], 0, 0, 0);
        if (g_green && s->kind == SES_QUALIFY && s->laps > 0 && g_lap == s->laps - 1 && settings_value("No AI Control", 1) > 0.5f)
            say(lang_tr("Enter Pits To Avoid Exceeding Lap Allowance"));
    }
    if ((bits & TRIGGER_FINISH) && g_cur_sector == 2) {
        /* A rolling start goes green before the line (start_update); the line itself only times laps. */
        g_cur_sector = 0;
        if (g_green) finish_lap(cross[0]);
    }
}

/* ---------- the track's free objects (spec_circuits 4), day and night (spec 1.6) ---------- */

/* The objects' 40 Hz pass runs with the cars' (spec_contact 17.1, sub_4625A0): in the AI's tick (ai.c: the cars advance,
   the objects advance, every car's collision pass meets them, the objects' pass), or around the player's own pass when
   there is no field (phys_set_objects_tick). When neither runs (no field, the player not driving), the session still
   owes them their passes, on its clock. */
static void objects_step(float dt) {
    double t;
    (void)dt;
    if (!objects_count()) return;
    while ((t = objects_tick_due(g_clock)) > 0) {
        objects_set_clock(t);
        objects_advance(t);
        objects_pass(t);
    }
}

/* The cars' pieces for the objects (objects.h ObjPartSource): the car of a grid key (ours, the safety car, AI car i), its
   model's piece (PHYS_GONE_* bit by the type and place), its vehicle slot for the replay's numbers (the safety car none);
   a shadow of its own with Shadows 3 or more as it comes off (spec_ombres 1.4). */
static int piece_source(int car, int type, int index, ObjPartMesh *out) {
    SpinPieceShape ps;
    int body, slot, half = type != OBJ_WHEEL && index >= PHYS_CHUNK ? index / PHYS_CHUNK : 0, bit;
    if (half) index %= PHYS_CHUNK;
    bit = type == OBJ_WHEEL ? index : type == OBJ_WING ? 4 + index : 6 + index;
    if (car == AI_GRID_PLAYER) {
        body = 0;
        slot = 0;
    } else if (car == AI_GRID_SC) {
        body = ai_sc_body();
        slot = -1;
    } else {
        int i = car - AI_GRID_FIELD;
        if (i < 0 || i >= ai_count()) return 0;
        body = ai_body(i);
        slot = ai_slot(i);
    }
    if (body < 0 || !(half ? spin_chunk_shape(body, bit, half, &ps) : spin_piece_shape(body, bit, &ps))) return 0;
    out->name = ps.name;
    out->big = ps.pts;
    out->nbig = ps.npts;
    out->first = ps.first;
    out->nfirst = ps.nfirst;
    memcpy(out->lo, ps.lo, sizeof(out->lo));
    memcpy(out->hi, ps.hi, sizeof(out->hi));
    out->grid_r = ps.grid_r;
    memcpy(out->pivot, ps.pivot, sizeof(out->pivot));
    out->slot = slot;
    out->shadow = !half && ps.has_cast && shadows_level() >= 3;
    return 1;
}

static int piece_slot_car(int slot) {
    int i, n = ai_count();
    if (slot == 0) return AI_GRID_PLAYER;
    for (i = 0; i < n; i++) {
        if (ai_slot(i) == slot) return AI_GRID_FIELD + i;
    }
    return -1;
}

/* The objects' pass around the player's own (no field): the session's clock at the call's start (objects_set_clock)
   plus the time into the call. */
static void obj_tick_advance(float t_into_call) {
    double now = g_obj_call_t0 + t_into_call;
    objects_set_clock(now);
    objects_advance(now);
}
static void obj_tick_pass(float t_into_call) {
    objects_pass(g_obj_call_t0 + t_into_call);
}

/* The vehicle sound of a hit by what was struck (spec_circuits 3.5; spec_collisions_joueur 11.1): HIT_WALL (40) for the
   road, wet, rumble strip, solid wall and guard rail names; HIT_OTHERCAR (45) for grass, dirt, gravel and tyre walls;
   the TDF's own InsideColl / OutsideColl (51); VS_HIT_CONE (50) for a free object (the likely one, spec 8.6). */
static int hit_kind_of(int surface) {
    switch (surface) {
    case TERRAIN_SOUND_GRASS:
    case TERRAIN_SOUND_DIRT:
    case TERRAIN_SOUND_GRAVEL:
    case TERRAIN_SOUND_TIREWALL:
    case TERRAIN_SOUND_CAR: return SOUND_HIT_CAR;
    case TERRAIN_SOUND_OWN_COLL: return SOUND_HIT_TIREWALL;
    case TERRAIN_SOUND_OBJECT: return SOUND_HIT_CONE;
    default: return SOUND_HIT_WALL;
    }
}

/* The results' Incident stream (spec_penalites 11; sub_5A7BD0, sub_491C60): a record of the player's own collision pass
   whose hit sound sounds is reported. The sound's volume v is (J - 1000) / 4000 (a free object's: 0.025 (0.004 J - 4), as
   the sound reads it), heard over 0.01, held to 1, and only when louder than what the same sound already asked in this
   frame (sub_5AFB20; the sound's sample by its level, round(3 v), the game's extra draw of a level not counted). The
   line: "<driver>(<slot>) reported contact (<v>) with another vehicle <driver>(<slot>)" for a car, else "... with
   <Cone|Post|Sign|Wheel|Wing|Part|Track|Immovable>", v in 31 steps (5 bits); never for a disqualified player. heard:
   the frame's volumes by sound (car 4 levels, wall 4, object, own collision sound). */
/* A record's impulse as the hit sounds weigh it (sub_5A7BD0): J, or for a free object the J' that gives its volume
   (J sqrt(1/m) - 4) / 40 under the others' law (J' - 1000) / 4000, m the object's mass. */
static float hit_sound_j(const PhysImpact *im) {
    if (im->rec_kind == PHYS_REC_OBJECT) {
        float m = objects_mass(im->rec_id);
        if (m > 0) return 1000.0f + 100.0f * (im->impulse / sqrtf(m) - 4.0f);
    }
    return im->impulse;
}

static void incident(const PhysImpact *im, float heard[10]) {
    static const char *const objs[OBJ_TYPES] = {"Cone", "Post", "Sign", "Wheel", "Wing", "Part"};
    char me[48], team[8], cls[8], text[256];
    int kind, level, at, t;
    float v, q;
    if (im->rec_kind == PHYS_REC_NONE || g_finish_status == 3 || g_rp_replay_mode) return;
    kind = hit_kind_of(im->surface);
    v = (hit_sound_j(im) - 1000.0f) * 0.00025f;
    if (!(v > 0.01f)) return;
    if (v > 1.0f) v = 1.0f;
    level = (int)(v * 3.0f + 0.5f);
    if (level > 3) level = 3;
    at = kind == SOUND_HIT_CAR ? level : kind == SOUND_HIT_WALL ? 4 + level : kind == SOUND_HIT_CONE ? 8 : 9;
    if (v <= heard[at]) return;
    heard[at] = v;
    q = (float)(int)(v * 31.0f + 0.5f) / 31.0f;
    apps_driver(me, sizeof(me), team, sizeof(team), cls, sizeof(cls));
    if (im->rec_kind == PHYS_REC_CAR) {
        snprintf(text, sizeof(text), "%s(%d) reported contact (%.2f) with another vehicle %s(%d)", me, 0, q, ai_bot_name(im->rec_id),
                 im->rec_id == -2 ? GAME_SLOTS - 1 : ai_slot(im->rec_id));
    } else {
        t = im->rec_kind == PHYS_REC_OBJECT ? objects_type(im->rec_id) : -1;
        snprintf(text, sizeof(text), "%s(%d) reported contact (%.2f) with %s", me, 0, q,
                 im->rec_kind == PHYS_REC_TRACK ? "Track" : im->rec_kind == PHYS_REC_IMMOVABLE ? "Immovable" : t >= 0 && t < OBJ_TYPES ? objs[t] : "Unknown");
    }
    results_stream("Incident", g_clock, text);
    {
        /* The test log's line (log.txt, with the session's messages). */
        int k = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len, "incident: %s (t %.2f s)\n", text, g_clock);
        if (k > 0 && g_msg_notes_len + k < (int)sizeof(g_msg_notes)) g_msg_notes_len += k;
        else g_msg_notes[g_msg_notes_len] = 0;
    }
}

/* Replay of the objects (spec_circuits 4.8): each event puts an object in its recorded state and wakes it; the objects'
   physics plays on, and the replayed cars meet them, as they did. A seek: a file starts the objects from their places
   and takes, for each, its latest event up to the time; an instant replay starts from the live state and takes, for
   each, its earliest event from the time on. */
static void rp_obj_latest(int slot, int kind, const void *data, int size) {
    (void)slot;
    if (kind >= REPLAY_EV_OBJECT && kind < REPLAY_EV_OBJECT + OBJ_TYPES) objects_replay_event(kind - REPLAY_EV_OBJECT, data, size, replay_time(), 1);
    if (kind == REPLAY_EV_CHUNK) objects_replay_chunk(data, size, replay_time(), 1);
}

static void rp_obj_earliest(int slot, int kind, const void *data, int size) {
    (void)slot;
    if (kind >= REPLAY_EV_OBJECT && kind < REPLAY_EV_OBJECT + OBJ_TYPES) objects_replay_event(kind - REPLAY_EV_OBJECT, data, size, replay_time(), 2);
    if (kind == REPLAY_EV_CHUNK) objects_replay_chunk(data, size, replay_time(), 2);
}

static void rp_objects_seek(double t) {
    if (g_rp_instant) {
        objects_restore();
        objects_scan_begin(2);
        replay_events(t, g_rp_live + 1.0, rp_obj_earliest);
    } else {
        objects_reset();
        objects_scan_begin(1);
        replay_events(-1.0e30, t, rp_obj_latest);
    }
    g_rp_obj_t = t;
}

/* After each replay step: the objects run on the replay's time (40 Hz), or a seek when it went back or far ahead. The
   replayed cars run no collision pass (the game's pass is a local car's, sub_5A7BD0): the objects follow their events
   and their own physics, objects against objects. */
static void rp_objects_step(float dt) {
    double t = replay_time();
    track_animate(dt);
    if (t < g_rp_obj_t - 1.0e-3 || t > g_rp_obj_t + 5.0) {
        rp_objects_seek(t);
        return;
    }
    while (g_rp_obj_t + 0.025 <= t) {
        g_rp_obj_t += 0.025;
        objects_set_clock(g_rp_obj_t);
        objects_advance(g_rp_obj_t);
        objects_pass(g_rp_obj_t);
    }
}

static int sound_surface_of(int terrain_sound) {
    switch (terrain_sound) {
    case TERRAIN_SOUND_WET: return SOUND_SURF_WET;
    case TERRAIN_SOUND_GRASS: return SOUND_SURF_GRASS;
    case TERRAIN_SOUND_DIRT: return SOUND_SURF_DIRT;
    case TERRAIN_SOUND_GRAVEL: return SOUND_SURF_GRAVEL;
    case TERRAIN_SOUND_RUMBLE: return SOUND_SURF_RUMBLE;
    default: return SOUND_SURF_DRY;
    }
}

/* The effects' sounds of the car heard (spec_effets 6.4, 7.2): its backfire (one of VS_BACKFIRE_1..3), VS_ON_FIRE at
   its flames' intensity; the other cars' are given with them (field_sound). */
static void fx_sounds(SoundCarState *s, int car) {
    s->backfire = vfx_take_backfire_sound(car);
    s->fire = vfx_fire(car);
}

/* Where a car's tyre sounds come from (spec_son 3.2, sub_59FCA0): its wheels' centres in its axes, at their height of
   the moment. The player's from its physics wheels (snd_tyre_take); an AI car's from its model's wheels moved by the
   offsets its suspension gives them (ai_wheels), the AI giving no wheel position of its own. */
static void sound_wheel_points(int body, int ai, SoundCarState *s) {
    float steer[4], roll[4], off[4][3];
    int c, k;
    if (ai < 0 && g_snd_tyre.pt_on) {
        memcpy(s->wheel_pt, g_snd_tyre.pt, sizeof(s->wheel_pt));
        return;
    }
    memset(off, 0, sizeof(off));
    if (ai >= 0) ai_wheels(ai, steer, roll, off);
    for (c = 0; c < 4; c++) {
        float r = 0;
        if (!spin_body_wheel_geom(body, c, s->wheel_pt[c], &r)) memset(s->wheel_pt[c], 0, sizeof(s->wheel_pt[c]));
        else for (k = 0; k < 3; k++) s->wheel_pt[c][k] += off[c][k];
    }
}

/* The other cars of the field (spec_son 0), after the car heard: each AI car's engine, gearbox, gear changes, backfire
   and fire from its place; then the vehicles' sounds, the ambience and the voices of the step. heard: the AI car the
   camera follows (already given), -1 none. */
/* The spotter's frame (spec_son 10.7, sub_54F1E0): the player's car and the field as it looks at them, then its queue.
   Its vehicle phase is the green flag's (5): racing, no caution, not over; not finished; out of the pit lane. */
static void spot_frame(void) {
    static SpotCar *cars;
    static int cap;
    SpotFrame f;
    SpotCar me;
    ReplayCar rc;
    float lo[3], hi[3], cg[3];
    int i, n = ai_count(), k = 0;
    memset(&f, 0, sizeof(f));
    memset(&me, 0, sizeof(me));
    if (n > cap) {
        SpotCar *nc = realloc(cars, (size_t)n * sizeof(SpotCar));
        if (nc) {
            cars = nc;
            cap = n;
        }
    }
    memset(&rc, 0, sizeof(rc));
    if (rp_car(0, &rc)) {
        memcpy(me.pos, rc.pos, sizeof(me.pos));
        memcpy(me.rot, rc.rot, sizeof(me.rot));
        memcpy(me.vel, rc.vel, sizeof(me.vel));
        memcpy(me.spin, rc.spin, sizeof(me.spin));
        if (phys_box(lo, hi, cg)) spotter_box(lo, hi, cg, &me);
        me.present = g_driving && !g_in_pits;
    }
    me.id = 0;
    for (i = 0; i < n && i < cap; i++) {
        SpotCar *c = &cars[k];
        memset(c, 0, sizeof(*c));
        memset(&rc, 0, sizeof(rc));
        c->id = 1 + i;
        if (!rp_car(1 + i, &rc)) continue;
        memcpy(c->pos, rc.pos, sizeof(c->pos));
        memcpy(c->rot, rc.rot, sizeof(c->rot));
        memcpy(c->vel, rc.vel, sizeof(c->vel));
        if (!rc.no_spin) memcpy(c->spin, rc.spin, sizeof(c->spin));
        if (ai_rival_box(i, lo, hi, cg)) spotter_box(lo, hi, cg, c);
        c->present = !car_ai_parked(i) && !rc.in_pits;
        k++;
    }
    f.clock = g_clock;
    f.session = g_sessions[g_session].kind;
    f.oval = track_is_oval();
    f.racing = g_active && !g_over && g_finish_status == 0 && (!race_session_is_race() || (g_green && g_yel == YEL_NONE));
    f.player = &me;
    f.cars = cars;
    f.count = k;
    spotter_frame(&f);
}

/* A replayed or remote car's tyres (spec_son 3.5, sub_59F260, the game's control types 2 and 3): each wheel's ground
   block, its contact from the wheel's height over the ground (body: the car's wheels; pos, rot: its pose; susp: each hub's
   height from its modelled place), the intensity of its hard mark from its compact state (state, 0 none). */
static void tyre_sound_at(int body, const float pos[3], const float rot[9], const float susp[4], const unsigned char *state,
                          int roll[4], int skid[4], float contact[4], float hard[4]) {
    int c;
    for (c = 0; c < 4; c++) {
        float ctr[3], r = 0, w[3], y = 0, nrm[3];
        const TrackTerrain *ter;
        int k;
        roll[c] = skid[c] = 0;
        contact[c] = hard[c] = 0;
        if (!spin_body_wheel_geom(body, c, ctr, &r)) continue;
        ctr[1] += susp[c];
        for (k = 0; k < 3; k++) w[k] = pos[k] + rot[k] * ctr[0] + rot[3 + k] * ctr[1] + rot[6 + k] * ctr[2];
        ter = 0;
        if (!track_surface(w[0], w[2], w[1] + 1.0f, &y, nrm, &ter)) continue;
        contact[c] = 10.0f * (y + r + 0.05f - w[1]);
        contact[c] = contact[c] < 0 ? 0 : contact[c] > 1.0f ? 1.0f : contact[c];
        roll[c] = ter ? ter->snd_roll : 17;
        skid[c] = ter ? ter->snd_skid : 34;
        if (state) hard[c] = (float)((state[3 - c] >> 3) & 7) / 7.0f; /* wheel c: byte 3 - c */
    }
}

static void field_sound(float dt, int heard) {
    int i, n = ai_count();
    for (i = 0; i < n; i++) {
        AiSound as;
        SoundOther o;
        float rot[9];
        int remote = ai_remote(i) && !rp_on();
        int back = i == heard ? 0 : vfx_take_backfire_sound(1 + i);
        if (i == heard || !ai_sound(i, &as)) continue;
        if (!sound_other_loaded(1 + i, as.veh_file) && as.present) other_sound_load(i, as.veh_file);
        memset(&o, 0, sizeof(o));
        /* A remote car sounds while it is shown (its engine from its machine's revs and throttle, spec_multijoueur 11:
           the controls and the engine's speed travel in its state), collidable or not. */
        o.present = as.present && (remote ? ai_shown(i, o.pos, rot, o.vel) : car_ai_rival(i, o.pos, rot, o.vel));
        if (remote && o.present) {
            /* Its tyres, heard whether it is watched or not (spec_son 3.5: the game's remote cars, type 2, as its
               replayed ones): from its pose shown here, its hubs as its machine sent them and its compact state (the
               effects' event, protocol 15). Until 4 December 2026 a remote car had no tyre sound. */
            float steer[4], roll[4], off[4][3], susp[4];
            int k;
            ai_wheels(i, steer, roll, off);
            for (k = 0; k < 4; k++) susp[k] = off[k][1];
            o.replayed = 1;
            tyre_sound_at(ai_own_body(i), o.pos, rot, susp, 1 + i < VFX_CARS && g_fx_net_on[1 + i] ? g_fx_net_state[1 + i] : 0, o.roll_id, o.skid_id,
                          o.rp_contact, o.rp_skid);
        }
        o.rpm = as.rpm;
        o.idle_rpm = as.idle_rpm;
        o.max_rpm = as.rev_limit;
        o.throttle = as.throttle;
        o.gear = as.gear;
        o.shaft_rpm = as.shaft_rpm;
        o.torque = as.torque;
        o.speed_frac = as.speed_frac;
        o.backfire = back;
        o.fire = vfx_fire(1 + i);
        /* Its passes' hit (spec_contact 16.10). */
        o.impact_impulse = as.hit_j;
        o.impact_kind = hit_kind_of(as.hit_surface);
        memcpy(o.impact_pt, as.hit_pt, sizeof(o.impact_pt));
        /* Its body scraping (spec_son 13.2). */
        o.scrape = as.scrape;
        o.scrape_pitch = as.scrape_pitch;
        memcpy(o.scrape_pt, as.scrape_pt, sizeof(o.scrape_pt));
        sound_other(1 + i, &o);
    }
    {
        /* The start lights' sounds (spec_son 7): one at each light more, the green's when they go out; and the phase the
           crowd follows in a race: the lights (seconds to the green), the race (laps done over its laps - 1), its end. */
        static int was_mode, was_lit;
        static float over_t = -1.0f;
        int count = 0, lit = 0, mode = race_start_lights(&count, &lit);
        if (mode == 1 && lit > (was_mode == 1 ? was_lit : 0)) sound_event(SOUND_EV_LIGHT_RED);
        if (mode == 2 && was_mode == 1) sound_event(SOUND_EV_LIGHT_GREEN);
        was_mode = mode;
        was_lit = lit;
        if (!g_over) over_t = -1.0f;
        else if (over_t < 0) over_t = g_clock;
        if (!race_session_is_race()) {
            sound_race_phase(0, 0);
        } else if (g_over) {
            sound_race_phase(8, g_clock - over_t);
        } else if (g_green) {
            int total = laps_total();
            sound_race_phase(5, total > 1 ? (float)leader_laps() / (float)(total - 1) : 1.0f);
        } else if (g_walk_on) {
            sound_race_phase(2, 0);
        } else if (mode == 1) {
            sound_race_phase(4, g_lights_t0 + 4.0f - g_clock);
        } else {
            sound_race_phase(0, 0);
        }
    }
    spot_frame();
    sound_field_frame(dt);
}

/* The engine, tyres and body as heard from the current camera. */
static void car_sound(float dt) {
    SoundCarState s;
    PhysProbe probe;
    AiDash ad;
    float speed = phys_speed();
    int i, watched = !g_driving && g_monitor_seen && g_follow_ai >= 0 && ai_dash(g_follow_ai, &ad);
    memset(&s, 0, sizeof(s));
    phys_probe(&probe);
    /* The monitor's AI car is heard with its own vehicle's sounds. */
    sound_car_watch(watched ? ad.veh_file : 0);
    if (watched) {
        /* The monitor's AI car: its engine, pedals and speed, its tyres rolling on the road. */
        speed = ad.speed;
        s.rpm = ad.rpm;
        s.idle_rpm = ad.idle_rpm > 0 ? ad.idle_rpm : probe.idle_rpm;
        s.max_rpm = ad.rev_limit > 0 ? ad.rev_limit : phys_rev_limit();
        s.throttle = ad.throttle;
        s.brake = ad.brake;
        s.speed = speed;
        s.gear = ad.gear;
        sound_gear_owner(1 + g_follow_ai, s.gear);
        s.shifted_up = s.gear > g_sound_gear;
        s.shifted_down = s.gear < g_sound_gear;
        g_sound_gear = s.gear;
        if (s.shifted_down) g_downshift_time = ad.downshift_delay > 0 ? ad.downshift_delay : 0.2f;
        else if (g_downshift_time > 0) g_downshift_time -= dt;
        s.downshifting = g_downshift_time > 0;
        for (i = 0; i < 4; i++) {
            s.wheel_speed[i] = speed;
            s.load[i] = (ad.mass > 0 ? ad.mass : g_mass) * 2.45f;
        }
        /* Its tyre sounds from its wheels (spec_son 3.1): the AI tyre's g, Fmax and sliding speed at its 40 Hz tick;
           a car that is not on the player's physics skids from g 0.5 and never scrubs. */
        s.have_grip = ai_tyre_sound(g_follow_ai, s.grip, s.fmax, s.slide_speed, s.roll_id, s.skid_id);
        s.full_physics = 0;
        s.non_player = !race_camera_inside();
        s.inside = race_camera_inside();
        {
            /* The vehicle 1 + i: its own sounds, its place; its gearbox and the share of its top speed from its tick. */
            AiSound as;
            s.car = 1 + g_follow_ai;
            if (!sound_other_loaded(s.car, ad.veh_file)) other_sound_load(g_follow_ai, ad.veh_file);
            memcpy(s.pos, g_fpos, sizeof(s.pos));
            memcpy(s.rot, g_frot, sizeof(s.rot));
            memcpy(s.vel, g_fvel, sizeof(s.vel));
            /* The air around it, for its wind: the mean of its wake samples (spec_son 5). */
            ai_wake_mean(g_follow_ai, s.air);
            if (ai_sound(g_follow_ai, &as)) {
                s.drive_rpm = as.shaft_rpm;
                s.drive_torque = as.torque;
                s.speed_frac = as.speed_frac;
                /* Its passes' hit (spec_contact 16.10). */
                s.impact_impulse = as.hit_j;
                s.impact_kind = hit_kind_of(as.hit_surface);
                memcpy(s.impact_pt, as.hit_pt, sizeof(s.impact_pt));
                s.impact_pt_set = as.hit_j > 0;
                /* Its body scraping (spec_son 13.2). */
                s.scrape = as.scrape;
                s.scrape_pitch = as.scrape_pitch;
                memcpy(s.scrape_pt, as.scrape_pt, sizeof(s.scrape_pt));
            }
            for (i = 0; i < 4; i++) s.wheel_spin[i] = speed / 0.3f;
            sound_wheel_points(ai_body(g_follow_ai), g_follow_ai, &s);
            if (ai_remote(g_follow_ai) && !rp_on()) {
                /* A remote car watched: its tyres as every remote car's (spec_son 3.5, field_sound), its brakes as a
                   replayed car's (the pedal 0.75 when it brakes). */
                float steer[4], roll[4], off[4][3], susp[4];
                ai_wheels(g_follow_ai, steer, roll, off);
                ai_wheel_spin(g_follow_ai, s.wheel_spin, 0);
                for (i = 0; i < 4; i++) susp[i] = off[i][1];
                s.replayed = 1;
                tyre_sound_at(ai_own_body(g_follow_ai), g_fpos, g_frot, susp,
                              1 + g_follow_ai < VFX_CARS && g_fx_net_on[1 + g_follow_ai] ? g_fx_net_state[1 + g_follow_ai] : 0, s.roll_id, s.skid_id,
                              s.rp_contact, s.rp_skid);
            }
        }
        fx_sounds(&s, 1 + g_follow_ai);
        sound_car_update(&s, dt);
        field_sound(dt, g_follow_ai);
        {
            /* The player's own car (vehicle 0) while the monitor watches an AI car: parked in its garage (the monitor
               reloads it, and the AI never drives it there), it is off the track: silent (sub_5B2180: the engine only
               for a car on the track). Until 18 November 2026 nothing updated it: its engine kept the last speed it
               was given. */
            SoundOther parked;
            memset(&parked, 0, sizeof(parked));
            sound_other(0, &parked);
        }
        return;
    }
    s.rpm = probe.rpm;
    s.idle_rpm = probe.idle_rpm;
    s.max_rpm = phys_rev_limit();
    s.throttle = phys_engine_dead() ? 0 : pl_throttle();
    s.brake = pl_brake();
    s.speed = speed;
    s.gear = phys_gear();
    sound_gear_owner(0, s.gear);
    s.shifted_up = s.gear > g_sound_gear;
    s.shifted_down = s.gear < g_sound_gear;
    g_sound_gear = s.gear;
    if (s.shifted_down) g_downshift_time = phys_hdv("DRIVELINE", "DownshiftDelay", 0, 0.2f);
    else if (g_downshift_time > 0) g_downshift_time -= dt;
    s.downshifting = g_downshift_time > 0;
    {
        /* The starter (spec_son 4.5): the loop while it cranks, the catch once when its timer passes StarterTiming[2]
           with the engine still (under idle / 128). The gear changes' pitch: the share of the top speed. */
        static int was_cranking;
        PhysSound ps;
        float p[3], r[9];
        phys_sound(&ps);
        s.starter = ps.cranking;
        s.starting = was_cranking && !ps.cranking && probe.rpm < probe.idle_rpm / 128.0f;
        was_cranking = ps.cranking;
        g_sound_start = 0;
        s.speed_frac = ps.speed_frac;
        /* The gearbox's whine (spec_son 4.4, sub_5B1EB0) by the car's type: on the player's physics the output shaft's
           spin and torque; driven by the AI (an AI vehicle) the mean spin of the driven wheels x the final drive and the
           engine's torque, 0 in neutral, as every AI car's (phys_sound). Until 18 November 2026 the car driven by the AI
           kept the shaft's torque (the gearbox's ratio in it: a whine too loud in the low gears). */
        s.drive_rpm = ps.shaft_rpm;
        s.drive_torque = ps.torque;
        for (i = 0; i < 4; i++) s.wheel_spin[i] = ps.wheel_spin[i];
        s.car = 0;
        phys_body(p, r, s.vel);
        /* The air around it, for its wind: the mean of its wake samples (0 parked at the monitor; the AI's bot's when
           the AI drives it; spec_son 5). */
        ai_wake_mean(-1, s.air);
        memcpy(s.pos, g_pos, sizeof(s.pos));
        memcpy(s.rot, g_rot, sizeof(s.rot));
        sound_wheel_points(0, -1, &s);
        /* The starter's sound reads the full model's starter (sub_5A0430, type 0: the timers of the player's physics). The
           port launches the starter at the car's placement and runs it only while the player drives; the game resets the
           model at the monitor (sub_581D10) and launches it as the driver gets in: a parked car at the monitor does not
           crank. Driven by the AI, the car is of the AI's type: its sound reads the AI object's own timer (sub_5A0430,
           type 1), armed at the getting in (ai_player_starter) and run down by its passes. Until 18 November 2026 the
           starter's loop (52) sounded at the monitor without end. */
        if (!g_driving) s.starter = s.starting = 0;
    }
    for (i = 0; i < 4; i++) {
        float surface_speed = probe.wheel_rot[i] * probe.roll_radius[i];
        s.slip_lat[i] = probe.wheel_slip[i];
        s.wheel_speed[i] = surface_speed;
        s.slip_long[i] = (surface_speed - speed) / sim_fmaxf(speed, 1.0f);
        s.load[i] = probe.surface[i] < 0 ? 0 : probe.wheel_load[i];
        s.surface[i] = sound_surface_of(probe.surface[i]);
        /* The tyre sounds (spec_son 3.1): the wheels as the 40 Hz tick left them. */
        s.grip[i] = g_snd_tyre.g[i];
        s.fmax[i] = g_snd_tyre.fmax[i];
        s.slide_speed[i] = g_snd_tyre.vc[i];
        s.roll_id[i] = g_snd_tyre.roll[i];
        s.skid_id[i] = g_snd_tyre.skid[i];
    }
    s.have_grip = 1;
    /* The vehicle's type (spec_son 3.2, 3.3, 2.1): 0 on the player's physics (skids from g 0.83, the scrub, a priority
       more); driven by the AI the car is an AI vehicle (sub_47F710): skids from g 0.5, no scrub, no priority more (spec_
       controle_ia: "le jeu le lit sur l'objet"). Until 18 November 2026 the port kept type 0 under the AI: the AI tyre's g
       under 0.83 sounded skids and scrub the game does not. */
    s.full_physics = !pl_ai();
    s.impact = g_hit_j / g_mass;
    s.impact_impulse = g_hit_j;
    s.impact_kind = g_hit_kind;
    memcpy(s.impact_pt, g_hit_pt, sizeof(s.impact_pt));
    s.impact_pt_set = g_hit_j > 0;
    g_hit_j = 0;
    phys_scrape_sound(&s.scrape, &s.scrape_pitch, s.scrape_pt);
    s.inside = race_camera_inside();
    /* The horn held (57) and the traction control's cut of the last step (58 at min(1, 4 x it), spec_son 4). Both are
       the full model's while it drives (sub_5A6500, type 0): the horn's flag only outside the monitor (byte_AB8ADC
       clear), the cut 0 for the AI's type (its case writes 0) and for the car reloaded at the monitor (sub_581D10).
       Until 18 November 2026 both kept their last value at the monitor (a horn or a cut still sounding there). */
    s.horn = g_driving && g_horn;
    s.tc = g_driving && !pl_ai() ? phys_tc_cut() : 0.0f;
    s.traction_control = s.tc > 0;
    /* Going into reverse sounds as a gear up, as the game's gearbox calls it (spec_son 4.3). */
    if (s.shifted_down && s.gear < 0) {
        s.shifted_down = 0;
        s.shifted_up = 1;
    }
    fx_sounds(&s, 0);
    sound_car_update(&s, dt);
    field_sound(dt, -1);
}

static void rp_instant_step(const RaceInput *in, float dt);

/* ---------- what the player's driving aids read (spec_aides) ----------
   The AIW line (phys_set_line): each waypoint's line point E, wp_pos (E - perp x the dry latitude), perpendicular,
   the wet line's latitude (wp_path[1], for the wheels' wetness) and road widths, and the line's braking speed for Brake Help (waypoint +0xD0: the backward pass of the speed profile,
   built by ai.c for the player's vehicle, ai_brake_help_speed; -1 before it is built). The nearest waypoint is the
   game's (track_nearest_wp, sub_41AEE0). */
static int aid_line_get(int index, PhysWaypoint *o) {
    TrackPoint p;
    if (!track_line(index, &p)) return 0;
    o->e[0] = p.x;
    o->e[1] = p.y;
    o->e[2] = p.z;
    o->perp[0] = p.px;
    o->perp[1] = p.py;
    o->perp[2] = p.pz;
    o->wp[0] = p.x - p.px * p.dry;
    o->wp[1] = p.y - p.py * p.dry;
    o->wp[2] = p.z - p.pz * p.dry;
    o->wet = p.wet;
    o->width_l = p.width_l;
    o->width_r = p.width_r;
    o->v_brake = ai_brake_help_speed(index);
    o->prev = p.prev;
    o->next = p.next;
    return 1;
}

/* The game's search (sub_41AEE0 with the collision widths, as every call of the game passes; track_nearest_wp). Until
   16 November 2026 (night) the port walked downhill by the horizontal distance to the line point over the previous,
   next, link and pit waypoints, with a full search beyond 20 m and every 360 calls. */
static int aid_line_nearest(const float pos[3], int hint) {
    return track_nearest_wp(pos, hint, 0);
}

/* At 53 bits, as the game's world pass runs them (sub_4625A0's tree; spec_multicorps 23): the aids' context of the
   player's step (sub_57BE30) and the controls' second (sub_5A6490). Evaluated so on the PC (simeval.h,
   PORT_AI_FLOAT_EVAL), until simeval_end.h; the rest of this file as the game's frame, at Direct3D's 24 bits (in
   float). */
#include "simeval.h"
/* The session's side of the aids, before each step: the player's stop as the team sees it (2 to the stall, 3 at
   it, 4 done), the stall and the garage spot, GarageDepth, the flag taken, and Hold Clutch On Start's window: a race's
   start lights, and the 0.33 s after the green of a standing start (spec_aides 9.4). */
static void aid_context(void) {
    PhysAidCtx x;
    float pos[3], yaw;
    int team = stall_pit();
    memset(&x, 0, sizeof(x));
    x.pit_state = stop_state() >= 2 ? stop_state() : 0;
    /* Autopit's holds after the service (spec_stands 8.5, 8.6): the lane worker (the game makes one for the player's car
       even when Pitcrew Detail draws none) that has not waved for 0.1 s; the exit's light at red, its objects and the
       line's direction at the car's waypoint. */
    x.crew_hold = !(g_worker.state == 2 && g_worker.clock > 0.1f);
    x.exit_red = !pit_exit_open();
    if (x.exit_red) {
        static int hint = -1;
        TrackPoint p, q;
        int wp = aid_line_nearest(g_pos, hint);
        hint = wp;
        x.exit_n = track_pit_exit_objects(x.exit_obj);
        if (wp >= 0 && track_line(wp, &p) && p.next >= 0 && track_line(p.next, &q)) {
            float d[3] = {q.x - p.x, q.y - p.y, q.z - p.z}, len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            int k;
            for (k = 0; k < 3; k++) x.line_dir[k] = len > 0 ? d[k] / len : 0;
        }
    }
    if (track_pit(team, pos, &yaw)) {
        x.stall_ok = 1;
        memcpy(x.stall, pos, sizeof(x.stall));
        x.stall_dir[0] = -sim_sinf(yaw);
        x.stall_dir[2] = -sim_cosf(yaw);
    }
    phys_aiw_q(spin_front_z(0), x.ref_q);
    if (g_spawn_spot >= 0 && track_garage(g_spawn_pit, g_spawn_spot, pos, &yaw)) {
        x.garage_ok = 1;
        memcpy(x.garage, pos, sizeof(x.garage));
    }
    x.garage_depth = g_garage_depth;
    x.finished = g_done;
    x.start_hold = race_session_is_race() && g_race_started &&
                   ((!g_green && g_lights_t0 >= 0) ||
                    (g_green && g_clock - g_green_time < 0.33f && g_start_mode != START_ROLLING && g_start_mode != START_FAST_ROLLING));
    /* ArcadeSupport (sub_57BE30, spec_petits_systemes 1): in a race with a standing start (types 0 and 1), brake and
       clutch held in the phases 0, 2 and 4 and the 0.33 s after the green: no false start. */
    if (g_arcade && race_session_is_race() && (g_start_mode == START_STANDING || g_start_mode == START_FORMATION)) {
        int ph = game_phase();
        x.arcade_hold = ph == 0 || ph == 2 || ph == 4 || (ph == 5 && g_clock - g_green_time < 0.33f);
    }
    phys_set_aid_ctx(&x);
}

/* A line of the switch's journal (test log; race_simlog_take writes it). */
static void ai_note(const char *text) {
    int n = snprintf(g_ai_notes + g_ai_notes_len, sizeof(g_ai_notes) - (size_t)g_ai_notes_len, "%s\n", text);
    if (n > 0 && g_ai_notes_len + n < (int)sizeof(g_ai_notes)) g_ai_notes_len += n;
}

/* The player's part of the word (sub_59D340): bit 1 and the highest effective level of each aid. */
static void ctl_player(void) {
    static const struct {
        int aid, shift, bits;
    } k[] = {{PHYS_AID_TC, 2, 3},        {PHYS_AID_ABS, 4, 3},          {PHYS_AID_STABILITY, 6, 3},  {PHYS_AID_SHIFT, 8, 3},
             {PHYS_AID_STEERING, 10, 3}, {PHYS_AID_BRAKING, 12, 3},     {PHYS_AID_CLUTCH, 14, 1},    {PHYS_AID_INVULNERABLE, 15, 1},
             {PHYS_AID_OPPOSITE, 16, 1}, {PHYS_AID_SPIN, 17, 1},        {PHYS_AID_AUTOPIT, 18, 1},   {PHYS_AID_LIFT, 19, 1},
             {PHYS_AID_BLIP, 20, 1}};
    size_t i;
    g_ctl_word |= 2u;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        unsigned lv = (unsigned)(phys_aid_level(k[i].aid) > 0 ? phys_aid_level(k[i].aid) : 0);
        unsigned cur = (g_ctl_word >> k[i].shift) & (unsigned)k[i].bits;
        if (k[i].aid == PHYS_AID_SHIFT) lv = cur | (lv & 3u);
        else if (lv > (unsigned)k[i].bits) lv = (unsigned)k[i].bits;
        if (lv > cur) g_ctl_word = (g_ctl_word & ~((unsigned)k[i].bits << k[i].shift)) | (lv << k[i].shift);
    }
}

/* Once a second of the session (sub_5A6490): the AI's bit or the player's. */
static void ctl_second(void) {
    if (g_clock < g_ctl_next) return;
    g_ctl_next = g_clock + 1.0f;
    if (pl_ai()) g_ctl_word |= 1u;
    else ctl_player();
}
#include "simeval_end.h"

/* The switch itself (sub_47F710): to the AI, its bit, the force feedback reset (sub_4B3C90), the AI's reset (ai.c);
   back, the player's bit, the AI's limiter kept silently, the brakes held for the rest of a service at the stall. */
static void ai_switch(void) {
    char line[200];
    if (!pl_ai()) {
        AiPlayerService svc;
        int serving = g_pit_state == PIT_SERVICE;
        if (serving) {
            /* During the service: its repair is the car's from its start (sub_560670, put on the full model now, which
               waits; ai.c puts it on the AI's car), the full model off its jacks (the AI's car stands on its own). */
            static const float down[4] = {0, 0, 0, 0};
            pit_service_view(&svc);
            if (g_pit_service) service_repair();
            phys_set_jacks4(down);
        }
        if (!ai_player_take(g_pit_state, g_pl_approach, serving ? &svc : 0, g_clock, 1)) return;
        ai_player_lap(g_lap, -1.0f);
        if (serving && ai_player_serving()) {
            /* At its stall (its point R within 1.75 m of the mark, sub_42D560): the AI holds it there (the game's state
               2) and the service goes on as it began (sub_563220 whatever the type): its time, its information, the
               crew's work; at its release the AI takes the car away (pit_ai_object). Until 26 November 2026 the AI
               drove off the stall (the car's origin measured, not its R) and the crew's work was cut short. */
            g_pit_kept = 1;
        } else if (serving) {
            /* Further from it (the car stopped up to 5 m past the mark): the AI goes on through the lane (9). */
            g_pit_state = PIT_APPROACH;
            hud_message_remove_containing(lang_tr("Pit Timer:"));
        }
        g_ctl_word |= 1u;
        ffb_reset();
        g_steer_input = 0;
        g_ai_stops = ai_player_stops();
        snprintf(line, sizeof(line), "aitoggle: to the AI at t %.3f, speed %.2f m/s, gear %d, stop state %d, approach flag %d%s", g_clock,
                 phys_speed(), phys_gear(), g_pit_state, g_pl_approach, g_pit_kept ? ", held at its stall: its service goes on" : "");
    } else {
        int lim = 0;
        float left = 0, before[3];
        AiPlayerStop sv;
        memcpy(before, g_pos, sizeof(before));
        ai_player_stop_view(&sv);
        if (!ai_player_give(&lim, &left)) return;
        g_limiter = lim;
        ctl_player();
        if (g_pit_kept) {
            /* The player's own service the AI held: it goes on on the player's side as it began (its jacks, its flow,
               its end: pit_update). */
            g_pit_kept = 0;
        } else if (left > 0) {
            /* The service goes on whatever the type (sub_563220): its start, its description and the rest of the
               fuel's flow are the AI's service's. */
            g_pit_state = PIT_SERVICE;
            g_pit_ai_stop = 1;
            g_pit_service = 0;
            g_pit_stopgo = 0;
            g_pit_t0 = sv.stop ? sv.t0 : g_clock;
            g_pit_release = g_clock + left;
            g_pit_fuel_t0 = 1e9f;
            if (sv.stop && sv.flow) {
                g_pit_fuel_from = sv.from;
                g_pit_fuel_to = sv.to;
                g_pit_fuel_rate = sv.rate;
                g_pit_fuel_t0 = sv.flow_t0;
            }
        }
        refresh_pose();
        snprintf(line, sizeof(line), "aitoggle: to the player at t %.3f, speed %.2f m/s, gear %d, rpm %.0f, limiter %d, service left %.1f s, fuel %.2f, pose moved %.3f m",
                 g_clock, phys_speed(), phys_gear(), phys_rpm(), lim, left, phys_fuel(),
                 sqrtf((g_pos[0] - before[0]) * (g_pos[0] - before[0]) + (g_pos[1] - before[1]) * (g_pos[1] - before[1]) +
                       (g_pos[2] - before[2]) * (g_pos[2] - before[2])));
    }
    ai_note(line);
}

/* Each step, at the command's place (sub_461870, spec 2.3): a press with nothing waiting sets the clock (now to the AI,
   after Driver Hotswap Delay back); while a switch waits, the countdown is posted again (the two texts taken out by
   their part first), and once its clock is passed the switch happens; "Vehicle is now controlled by AI" when the AI
   has the car. */
static void toggle_ai(int pressed) {
    if (pl_ai() && ai_player_home()) {
        /* The AI put the car in its garage at the end of a stop with the car finished or disqualified (sub_4292C0 event
           6 -> sub_480D90): the game makes it the player's car again there (the full model takes the car as the AI
           left it, at rest in its garage), without a message or a countdown (a switch still waiting is dropped), unless the starting driver's bit of AI Controls Driver gives it
           to the AI again (sub_59F670(1, 0): not ported, the AI keeps it parked). */
        int drv = (int)settings_value("Starting Driver", 0.0f), bits = (int)settings_value("AI Controls Driver", 2.0f);
        if (!(drv >= 0 && drv < 31 && ((bits >> drv) & 1))) {
            int lim = 0;
            float left = 0;
            if (ai_player_give(&lim, &left)) {
                char line[160];
                /* Placed in its garage (sub_47FA60 -> sub_55E180): the stop's state 4, the worker hidden; the crew as it
                   was. */
                g_pit_state = PIT_NONE;
                g_pit_ai_stop = 0;
                g_garage4 = 1;
                g_pit_mark = 1;
                g_pit_wp = -1;
                g_worker.state = 0;
                crew_placed();
                g_limiter = 0;
                ctl_player();
                refresh_pose();
                hud_message_remove_containing(lang_tr("AI Control:"));
                hud_message_remove_containing(lang_tr("Player Control:"));
                g_ai_due = -1.0f;
                g_ai_shown[0] = 0;
                snprintf(line, sizeof(line), "aitoggle: to the player in its garage at t %.3f (status %d)", g_clock, g_finish_status);
                ai_note(line);
                return;
            }
        }
    }
    if (g_ai_due < 0) {
        g_ai_shown[0] = 0;
        if (pressed) {
            float delay = settings_value("Driver Hotswap Delay", 3.0f);
            if (delay < 0) delay = 0;
            if (delay > 10000.0f) delay = 10000.0f;
            g_ai_due = pl_ai() ? g_clock + delay : g_clock;
        }
        return;
    }
    hud_message_remove_containing(lang_tr("AI Control:"));
    hud_message_remove_containing(lang_tr("Player Control:"));
    if (g_ai_due >= g_clock) {
        char text[48];
        int n = (int)floorf(g_ai_due + 0.5f - g_clock);
        snprintf(text, sizeof(text), "%s %d %s", lang_tr(pl_ai() ? "Player Control:" : "AI Control:"), n, lang_tr(n <= 1 ? "second" : "seconds"));
        hud_message(text, 3);
        if (strcmp(text, g_ai_shown) != 0) {
            /* Recorded once per text (the game posts it again every frame); the race's last message for the test log. */
            str_copy(g_message, sizeof(g_message), text);
            g_message_time = 4.0f;
            replay_message(g_clock, 0, text, 3);
            str_copy(g_ai_shown, sizeof(g_ai_shown), text);
        }
        return;
    }
    g_ai_due = -1.0f;
    g_ai_shown[0] = 0;
    ai_switch();
    if (pl_ai()) say(lang_tr("Vehicle is now controlled by AI"));
}

/* The car leaves the AI without a transfer (placed again, a new session: sub_4BD440, sub_480D90): the full model back. */
static void ai_drop(void) {
    if (pl_ai()) ai_note("aitoggle: the car back to the player without a transfer (placed again)");
    g_pit_kept = 0;
    ai_player_session();
    phys_player_ai_session();
    g_ai_due = -1.0f;
    g_ai_shown[0] = 0;
}
/* The car's commands of a step, in the order the game reads them each frame (sub_461870, spec_commandes 1.4): Reset
   Force Feedback, the 11 aids, Pit Request, Speed Limiter, brake bias, boost, Ignition, Starter, seat and mirror, Toggle
   AI Control, Driver Hot Swap; then Toggle use of hardware plugins (sub_463F90 -> sub_539CC0, each frame of the session).
   The commands read once a frame count on the frame's first step only (race_run_steps); the held ones on every step,
   whose dt adds up to the frame's game time. Pit Request is served by pit_update, the headlights above. The places
   marked "lot N" are those of the commands the next lots port (spec_commandes 20.3); they read in->cmd_value / cmd_on. */
_Static_assert(RACE_COMMANDS == CTL_COUNT, "RaceInput holds every command of the controller file");

/* Bias Forward / Rearward's own repeat (sub_45FA00), on the frame's time: the first press steps at once; held, a step
   after 0.5 s, then one every 0.06 s. */
static float g_bias_t[2];

static int bias_repeat(float *t, float dt) {
    if (*t == 0) {
        *t = 1.0e-9f;
        return 1;
    }
    if (*t > 0) {
        *t += dt;
        if (*t > 0.5f) {
            *t = 0.5f - *t;
            return 1;
        }
        return 0;
    }
    *t -= dt;
    if (*t < -0.06f) {
        *t += 0.06f;
        return 1;
    }
    return 0;
}

/* One step of the brake bias (sub_56C040): "Brake Bias (F:R) f:r" after the messages holding "Brake Bias (F:R)" are taken
   out; a car or a session that does not allow it says so. */
static void bias_command(int dir) {
    float r;
    char text[64];
    if (phys_brake_bias(dir, (garage_adjust_mask() & 0x20) != 0, &r)) {
        snprintf(text, sizeof(text), "%s %4.1f:%4.1f", lang_tr("Brake Bias (F:R)"), 100.0 - (double)r * 100.0, (double)r * 100.0);
        hud_message_remove_containing(lang_tr("Brake Bias (F:R)"));
        say(text);
    } else {
        say(lang_tr("Onboard brake bias adjustment not available"));
    }
}

/* One step of the boost chosen (sub_56C1F0): "Engine Boost: k/n" after the messages holding "Engine Boost:" are taken out. */
static void boost_command(int dir) {
    int k, n;
    char text[48];
    if (phys_boost_step(dir, (garage_adjust_mask() & 0x80) != 0, &k, &n)) {
        snprintf(text, sizeof(text), "%s %d/%d", lang_tr("Engine Boost:"), k, n);
        hud_message_remove_containing(lang_tr("Engine Boost:"));
        say(text);
    } else {
        say(lang_tr("Engine boost adjustment not available"));
    }
}

/* Toggle use of hardware plugins (spec_commandes 15; sub_539CC0, every frame of the session, in the car and at the
   monitor): the Vita has none; the switch and its messages, each taking the other out. */
static void hw_plugins_command(const unsigned char *on) {
    if (!on[CTL_HW_PLUGINS]) return;
    g_hw_plugins = !g_hw_plugins;
    hud_message_remove(lang_tr(g_hw_plugins ? "Hardware Plugins Disabled" : "Hardware Plugins Enabled"));
    say(lang_tr(g_hw_plugins ? "Hardware Plugins Enabled" : "Hardware Plugins Disabled"));
}

/* At 53 bits, as the game's world pass runs them (sub_4625A0's tree; spec_multicorps 23): the car's commands
   (sub_45F5F0, sub_45FA00, sub_461870). Evaluated so on the PC (simeval.h, PORT_AI_FLOAT_EVAL), until simeval_end.h;
   the rest of this file as the game's frame, at Direct3D's 24 bits (in float). */
#include "simeval.h"
static void car_commands(const RaceInput *in, float dt) {
    const unsigned char *on = in->cmd_on;
    /* Reset Force Feedback (spec_commandes 16): the game's message, then the effects made again (ffb.c; nothing to
       reset on the Vita, which has no motor). */
    if (on[CTL_RESET_FFB]) {
        say(lang_tr("Force Feedback Reset"));
        ffb_reset();
    }
    /* The 11 aids, CTL_STEERING_HELP ... CTL_AUTO_CLUTCH (spec_commandes 13): lot 6. */
    /* Speed Limiter (spec_commandes 6.3; sub_45F5F0, sub_56C000): the switch turns over only with the ignition on, the
       Autopit aid off (the car's aid byte +0xA0: Autopit drives the switch itself, limiter_autopit) and on a car that has
       a limiter (SpeedLimiter, +0x278C), its sound (VS_SPEED_LIMITER_TOGGLE) when it changes; then, on such a car, the
       messages holding "Speed Limiter:" go (the centre is not emptied) and its state is said, changed or not; a car
       without one says "Pitlane speed limiter is not available on this vehicle". Until 23 November 2026 the port turned
       it over under Autopit too. */
    if (in->speed_limiter) {
        int has = phys_has_speed_limiter();
        /* Any press puts out the hint of sub_577170 for the rest of the run (byte_73476C, sub_461870). */
        g_limiter_hint = 0;
        if (has && phys_ignition() && phys_aid_level(PHYS_AID_AUTOPIT) == 0) {
            g_limiter = !g_limiter;
            sound_event(SOUND_EV_LIMITER);
        }
        if (has) {
            char text[96];
            /* "Speed Limiter:" then "On" or "Off", each through the dictionary (sub_461870). */
            snprintf(text, sizeof(text), "%s %s", lang_tr("Speed Limiter:"), lang_tr(g_limiter ? "On" : "Off"));
            hud_message_remove_containing(lang_tr("Speed Limiter:"));
            say(text);
        } else {
            say(lang_tr("Pitlane speed limiter is not available on this vehicle"));
        }
    }
    /* Bias Forward / Rearward (6.1; sub_461870, sub_45FA00): each held one steps with its repeat; both held, the garage's
       step at every frame and the two repeats armed again. */
    {
        int fwd = on[CTL_BIAS_FORWARD] != 0, rwd = on[CTL_BIAS_REARWARD] != 0;
        if (fwd && rwd) {
            bias_command(0);
            g_bias_t[0] = g_bias_t[1] = 1.0e-9f;
        } else if (fwd) {
            if (bias_repeat(&g_bias_t[0], dt)) bias_command(-1);
            g_bias_t[1] = 0;
        } else {
            g_bias_t[0] = 0;
            if (rwd) {
                if (bias_repeat(&g_bias_t[1], dt)) bias_command(1);
            } else {
                g_bias_t[1] = 0;
            }
        }
    }
    /* Increment / Decrement Boost (6.2), and Temporary Boost held: the boost's last step applied while held. */
    if (on[CTL_INCREMENT_BOOST]) boost_command(1);
    if (on[CTL_DECREMENT_BOOST]) boost_command(-1);
    phys_boost_temporary(on[CTL_TEMPORARY_BOOST] != 0, (garage_adjust_mask() & 0x80) != 0);
    /* Ignition (6.4), Starter (6.5). A stalled engine restarts by itself unless a control is bound to Starter
       (spec_freins_moteur 2.6). */
    phys_set_starter_bound(controls_bound(CTL_STARTER));
    /* While the AI drives, these act on the frozen full model in the game, which the switch back overwrites (immediate
       starter): nothing here. */
    if (in->ignition && !pl_ai()) phys_ignition_toggle();
    if (in->starter && !pl_ai()) {
        phys_starter();
        g_sound_start = 1;
    }
    /* Adjust Seat Fore / Aft / Up / Down (8; sub_461870): only with the car watched in its cockpit view. Each held
       command moves its key by 0.02 m a second of the frame's time (Fore: Aft less, Aft: Aft more, Up and Down: Up),
       held to the bounds, nothing at a bound; with the keyboard's left Shift held, the mirror's instead (Horizontal,
       Vertical). When something moved: the sound VS_SEAT (60) or VS_MIRROR (59), and "Seat Position:  x / y" (or
       "Mirror Position:  x / y") in millimetres, x = -1000 Aft (-1000 Horizontal), y = 1000 Up (1000 Vertical), after the
       messages holding "Seat Position: " (or "Mirror Position: ") are taken out; the values go to the career's
       [VEHICLE] entry of the car (race_commands_frame). The game's text is "%s %d / %d" on "Seat Position: ". */
    if (view_cam() == CAM_COCKPIT) {
        int mirror = in->lshift != 0, moved = 0;
        float *a = mirror ? &g_mir_adj[0] : &g_seat[0], *b = mirror ? &g_mir_adj[1] : &g_seat[1], k = 0.02f * dt;
        if (on[CTL_SEAT_FORE] && *a != -SEAT_BOUND) {
            *a = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, *a - k));
            moved = 1;
        }
        if (on[CTL_SEAT_AFT] && *a != SEAT_BOUND) {
            *a = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, *a + k));
            moved = 1;
        }
        if (on[CTL_SEAT_UP] && *b != SEAT_BOUND) {
            *b = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, *b + k));
            moved = 1;
        }
        if (on[CTL_SEAT_DOWN] && *b != -SEAT_BOUND) {
            *b = sim_fmaxf(-SEAT_BOUND, sim_fminf(SEAT_BOUND, *b - k));
            moved = 1;
        }
        if (moved) {
            const char *what = lang_tr(mirror ? "Mirror Position: " : "Seat Position: ");
            char text[80];
            sound_event(mirror ? SOUND_EV_MIRROR : SOUND_EV_SEAT);
            snprintf(text, sizeof(text), "%s %d / %d", what, (int)floorf(-1000.0f * *a + 0.5f), (int)floorf(1000.0f * *b + 0.5f));
            hud_message_remove_containing(what);
            say(text);
            g_seat_dirty |= mirror ? 2 : 1;
        }
    }
    /* Toggle AI Control (14; spec_controle_ia 2.3): read in any session, the garage and the lane included. */
    /* A multiplayer client only with the server's Allow AI Toggle (spec_multijoueur 8.7, spec_controle_ia 2.5). */
    toggle_ai(on[CTL_TOGGLE_AI] && net_ai_toggle_ok());
    /* Driver Hot Swap (15): offline the server's permission (Allow Hotswaps) never comes; the game says so. In a
       multiplayer session the swap to a co-driver riding the car (net_hotswap, spec_multijoueur 6.2). */
    if (on[CTL_DRIVER_HOT_SWAP] && !(g_net_mode && net_hotswap())) say(lang_tr("HotSwapping Disallowed"));
    hw_plugins_command(on);
}
#include "simeval_end.h"

/* The glances' commands (sub_4390B0): Look Left / Right / Up / Down / Roll Left / Right, and with the free view off the
   Cam Turn and Tilt commands added (Turn Left to Look Left, Turn Right to Look Right, Tilt Up / Down to Look Up / Down,
   Tilt Left / Right to the rolls). */
static void looks_of(const RaceInput *in) {
    memcpy(g_look_cmd, in->look, sizeof(g_look_cmd));
    if (!g_free) {
        const float *v = in->cmd_value;
        g_look_cmd[0] += v[CTL_CAM_TURN_LEFT];
        g_look_cmd[1] += v[CTL_CAM_TURN_RIGHT];
        g_look_cmd[2] += v[CTL_CAM_TILT_UP];
        g_look_cmd[3] += v[CTL_CAM_TILT_DOWN];
        g_look_cmd[4] += v[CTL_CAM_TILT_LEFT];
        g_look_cmd[5] += v[CTL_CAM_TILT_RIGHT];
    }
}

/* Toggle Mirror (spec_commandes 7.3; sub_4390B0, the cameras' manager): on the car's cameras (nosecam, cockpit, TV
   cockpit, swingman) with a rear view, Rearview of the player file goes 0 <-> 1 in the cockpit without Virtual Rearview
   In Cockpit, else 0 -> 1 -> 2 -> 3 -> 0; the rear view on or off at once (written by race_commands_frame, its picture
   cleared once when it goes off). */
static void toggle_mirror(void) {
    int cam = view_cam(), v = g_rearview_set >= 0 ? g_rearview_set : (int)settings_value("Rearview", 1);
    if (cam != CAM_COCKPIT && cam != CAM_NOSE && cam != CAM_TV_COCKPIT && cam != CAM_SWINGMAN) return;
    if (!cockpit_has_mirror()) return;
    if (cam == CAM_COCKPIT && settings_value("Virtual Rearview In Cockpit", 0) < 0.5f) v = v ? 0 : 1;
    else v = (v + 1) % 4;
    g_rearview_set = v;
}

static void commands_save(void) {
    if (g_seat_dirty) {
        const char *veh = g_follow_ai < 0 ? g_veh_path : 0;
        if (g_seat_dirty & 1) {
            settings_store("Seat Adjustment Aft", g_seat[0]);
            settings_store("Seat Adjustment Up", g_seat[1]);
            apps_career_seat(veh, 0, g_seat[0], g_seat[1]);
        }
        if (g_seat_dirty & 2) {
            settings_store("Mirror Adjustment Horizontal", g_mir_adj[0]);
            settings_store("Mirror Adjustment Vertical", g_mir_adj[1]);
            apps_career_seat(veh, 1, g_mir_adj[0], g_mir_adj[1]);
        }
        g_seat_dirty = 0;
        g_seat_unsaved = 1;
        g_seat_quiet = 0;
    } else if (g_seat_unsaved && ++g_seat_quiet > 30) {
        settings_save();
        g_seat_unsaved = 0;
    }
    if (g_rearview_set >= 0) {
        settings_put("Rearview", (float)g_rearview_set);
        if (g_rearview_set == 0) g_mirror_clear = 1;
        g_rearview_set = -1;
    }
}

/* PhysInput.pass of the player's car: the step's commands from the input layer; at the stall being serviced the crew
   holds the car (no throttle, full brake). */
static void race_pass_input(void *ctx, float h, PhysInput *out) {
    stepin_pass(ctx, h, out);
    if (g_pit_state == PIT_SERVICE) {
        out->throttle = 0;
        out->brake = 1.0f;
    }
    /* The re-simulation's recorder: the step's commands as the physics takes them. */
    netreplay_pass(out);
}

/* The pit object of the player's car while the AI drives it (pitcrew.cpp runs it for every car, whoever drives it;
   spec_stands 8.3, 11.1, 14): the AI's request (sub_4277C0 -> sub_562F90: the state 1 from 0 or 4, without a message)
   and its withdrawal (sub_427840 -> sub_562FB0), the request given up after Preparation[0] (sub_563750); the entry and
   the exit of the lane are timing's (pit_object_in, pit_object_out); the AI's service at the stall is the state 3,
   its start and end the service's (sub_562CA0, sub_563220), its description the AI's times (no preparation for a car
   of the AI's type, sub_560670), "Pit Timer" posted at each step (sub_563750: the local player's stall); its end the
   state 4 (a stop of 0 s too). The fuel's flow is the AI's (ai.c). Until 22 November 2026 the port had none of this
   while the AI drove: no crew, no stop information, the worker left in the lane. */
static void pit_ai_object(void) {
    AiPlayerStop s;
    static int asked_by_ai;
    if (!ai_player_stop_view(&s)) return;
    if (g_pit_kept) {
        /* The player's service the AI took over: the pit object's own goes on, its information posted, its end at its
           release (sub_563220: service_done, the AI's car keeping its jacks and tank; the AI's stop ends then too). */
        if (g_pit_state != PIT_SERVICE) {
            g_pit_kept = 0;
            return;
        }
        pit_timer_say();
        if (g_clock >= g_pit_release) service_done();
        return;
    }
    if (s.asked && (g_pit_state == PIT_NONE || g_pit_state == PIT_LEAVING)) {
        g_pit_state = PIT_REQUESTED;
        g_pit_request = g_clock;
        crew_show();
        asked_by_ai = 1;
    } else if (g_pit_state == PIT_REQUESTED && ((asked_by_ai && !s.asked) ||
                                                CLK24(g_clock - g_pit_request) > phys_hdv("PITMENU", "Preparation", 0, 150.0f))) {
        g_pit_state = PIT_NONE;
    }
    if (g_pit_state != PIT_REQUESTED) asked_by_ai = 0;
    if (s.stop && s.t0 != g_pit_kept_t0 && (g_pit_state != PIT_SERVICE || g_pit_t0 != s.t0)) {
        g_pl_approach = 0;
        g_pit_state = PIT_SERVICE;
        g_pit_ai_stop = 1;
        g_pit_service = 0;
        g_pit_stopgo = 0;
        g_pit_t0 = s.t0;
        g_pit_release = s.until;
        g_pit_fuel_t0 = 1e9f;
        pit_desc_ai(&s);
    }
    if (g_pit_state == PIT_SERVICE) {
        if (s.stop) pit_timer_say();
        else {
            g_pit_state = PIT_LEAVING;
            g_pit_ai_stop = 0;
        }
    }
    if (ai_player_stops() != g_ai_stops && !s.stop && g_pit_state != PIT_SERVICE) {
        /* A stop of 0 s (the arrival's state 3 ends at once, sub_563220): the state 4. */
        g_pit_state = PIT_LEAVING;
    }
}

/* A step while the AI drives the player's car (spec_controle_ia 4): no step of the full model (frozen), no aid, no
   CrashRecovery or removal of the player's own (the AI's are ai.c's), no lane speeding counted; the player's pit menu
   given to the AI's stops; the rest of the session as when the player drives. The AI's tick steps the car (step_field). */
static void ai_steps(float dt) {
    int why = 0;
    {
        /* The player's pit menu as the AI's stop will serve it: fuel to (litres), tyre wheels, repair level. */
        float from = phys_fuel(), to = relative_fuel() ? sim_fminf(phys_fuel_capacity(), sim_fmaxf(1.0f, from + fuel_choice())) : fuel_choice();
        int l, mask = 0;
        for (l = PL_TIRES; l <= PL_RR; l++) {
            if (g_pl[l].visible && g_pl[l].option > 0) mask |= k_pl_wheels[l];
        }
        ai_player_pit_plan(to, mask, g_pl[PL_DAMAGE].visible && g_pl[PL_DAMAGE].count > 1 ? g_pl[PL_DAMAGE].option : 0);
    }
    follow_set(0);
    cameras_pending(dt);
    session_clock(dt);
    weather_step(dt);
    start_update();
    timing();
    steward_update(dt);
    step_field(dt);
    refresh_pose();
    pit_ai_object();
    crew_step(dt);
    /* The steering wheel drawn follows the AI's steering command (spec_controle_ia 4.8), or the player's manual input. */
    g_steer_input = pl_ai() ? ai_player_steer_input() : stepin_steer();
    if (ai_player_stops() != g_ai_stops) {
        /* A stop of the AI at the stall: the menu moves on as after the player's (service_done's bookkeeping; the results'
           pit stop is the AI's). */
        PhysSetting *ns = phys_setting_find("GENERAL.NumPitstops");
        int planned = ns ? (int)phys_setting_value(ns) : 0;
        g_ai_stops = ai_player_stops();
        g_stops_done++;
        if (planned > 0) fuel_option_from(planned_fuel(g_stops_done + 1 > 3 ? 3 : g_stops_done + 1));
        damage_line();
    }
    if (ai_player_retired(&why) && !g_done && race_session_is_race() && g_green) take_flag("Retired");
    {
        /* The tyre sounds of the car as the AI's last pass left it. */
        PhysFx fx;
        phys_fx(&fx);
        snd_tyre_take(&fx);
    }
    fx_record();
    objects_step(dt);
    track_animate(dt);
    car_sound(dt);
    ctl_second();
    if (g_clock >= g_ai_log_next) {
        char line[400];
        g_ai_log_next = g_clock + 1.0f;
        if (ai_player_debug_line(line, sizeof(line))) {
            char out[640];
            snprintf(out, sizeof(out), "%s t=%.2f due=%.2f gear=%d rpm=%.0f kph=%.1f lap=%d green=%d s1=%d lapstart=%.1f sector=%d pits=%d mon=%.1f phase=%d exit=%s status=%d",
                     line, g_clock, g_ai_due, phys_gear(), phys_rpm(), phys_speed() * 3.6f, g_lap, g_green, g_s1_seen, g_lap_start, g_cur_sector,
                     g_in_pits, g_mon_t0, game_phase(), pit_exit_open() ? "green" : "red", g_finish_status);
            ai_note(out);
        }
    }
}

/* The limiter's switch at each step of the player's car (sub_57BE30 -> sub_56C000, spec_aides 12 point 2): with the
   Autopit aid (the car's aid byte +0xA0), on in the pit lane and off everywhere else, on any car; without it, off on a
   car that has no limiter (SpeedLimiter 0), left to the command on one that has. The sound when it changes on a car
   with a limiter (sub_56C000 called not silent). Until 23 November 2026 the port left it on out of the lane under
   Autopit, without the sound. */
static void limiter_autopit(void) {
    int autopit = phys_aid_level(PHYS_AID_AUTOPIT) != 0, has = phys_has_speed_limiter(), on;
    if (autopit) on = g_in_pits;
    else if (!has) on = 0;
    else return;
    if (g_limiter != on) {
        g_limiter = on;
        if (has) sound_event(SOUND_EV_LIMITER);
    }
}

void race_update(const RaceInput *in, float dt) {
    PhysInput p;
    float limit_kph = race_pit_limit_kph();
    if (!g_active || !g_driving) {
        return;
    }
    if (g_rp_instant) {
        /* Instant replay in a single-player session: the session is paused (no physics, clock or field), only the
           replay time moves. */
        rp_instant_step(in, dt);
        return;
    }
    /* Vehicle Removal (dword_AB8AE0 = 2, spec_replacements 8) and the stop at a stall of a closed lane: back to the
       monitor at once. (The 5 s way back of a finished or disqualified player is race_auto_monitor's.) */
    if (g_monitor_at >= 0 && g_clock >= g_monitor_at) {
        g_monitor_at = -1.0f;
        race_stop_drive();
        return;
    }
    /* The keyboard's Space in a race (sub_48B200: the steward's +228, kept until the session starts again). */
    if (in->space && race_session_is_race() && !g_rp_replay_mode) g_space = 1;
    if (in->reset && race_session_is_race() && !g_rp_replay_mode &&
        (g_green || (g_race_started && g_start_mode != START_STANDING && g_lights_t0 < 0))) {
        /* The Restart Race command (spec_commandes 11.4; sub_482F60, sub_463490): only in a race, in the formation (the
           game's phase 3) or from the green to the end (5 to 8), as the exit menu's choice; before the formation, under
           the start lights and in any other session, nothing. */
        snprintf(g_restart_note, sizeof(g_restart_note), "Restart Race command at %.1f s", g_clock);
        restart_race();
        return;
    }
    /* The five camera commands (spec_cameras 1); a held rear look blocks Driving Cameras. */
    g_rear_look = in->look_yaw > 3.0f;
    if (in->driving_cameras && !camera_director_armed()) press_driving();
    if (in->onboard_cameras && !camera_director_armed()) press_onboard();
    if (in->swingman_camera && !camera_director_armed()) press_swingman();
    if (in->spectator_cameras && !camera_director_armed()) press_spectator();
    if (in->tracking_cameras && !camera_director_armed()) press_tracking();
    if (in->headlights) headlights_command();
    if (in->cmd_on[CTL_TOGGLE_MIRROR]) toggle_mirror();
    car_commands(in, dt);
    /* Horn (spec_commandes 7.2; sub_5A6500): the car's horn flag while held, the sound 57 kept up meanwhile (car_sound).
       Only the full model's case (type 0) writes the flag: driven by the AI the car keeps the one it had when the AI
       took it. */
    if (!pl_ai()) g_horn = in->cmd_on[CTL_HORN] != 0;
    g_look_yaw = in->look_yaw + in->look_x * 2.6f;
    looks_of(in);
    g_look_pitch = in->look_y * 0.6f;
    /* The player's commands of each step of 1/360 s come from the input layer (stepin.h, race_pass_input); the
       requests of the port's test words go with the call's first. */
    memset(&p, 0, sizeof(p));
    p.shift = in->shift;
    p.select_gear = in->select_gear;
    p.pass = race_pass_input;
    {
        const char *m = phys_take_message();
        /* The physics' messages are the game's English keys: through the dictionary here, on the main thread
           (sub_577170, sub_57BE30 translate them as they post them). */
        if (m) say(lang_tr(m));
    }
    if (pl_ai()) {
        ai_steps(dt);
        return;
    }
    /* The limiter's switch at each step (sub_57BE30 -> sub_56C000): limiter_autopit. Then the hint (sub_577170), once in
       the run while no Speed Limiter key was pressed: the switch on, a gear engaged, out of the pit lane: "Turn off speed
       limiter: <its key>" or, the command unbound, "Your speed limiter is on but you haven't assigned a control to turn
       it off" (level 3, through the dictionary, the key's name too). */
    limiter_autopit();
    if (g_limiter_hint && g_limiter && phys_gear() != 0 && !g_in_pits) {
        char key[64], text[192];
        g_limiter_hint = 0;
        key[0] = 0;
        if (controls_assigned(CTL_SPEED_LIMITER)) controls_binding_text(CTL_SPEED_LIMITER, key, sizeof(key));
        if (!key[0] || strcasecmp(key, "-EMPTY-") == 0) snprintf(text, sizeof(text), "%s", lang_tr("Your speed limiter is on but you haven't assigned a control to turn it off"));
        else snprintf(text, sizeof(text), "%s %s", lang_tr("Turn off speed limiter:"), lang_tr(key));
        say(text);
    }
    /* The pit limiter: the car's own SpeedLimiter caps the throttle on the series' pit speed, every step
       (spec_freins_moteur 4.5), on the game's float Vp (pit_vp); a car without one ignores the switch unless Autopit
       forced it. */
    phys_speed_limiter(g_limiter, limit_kph > 0 ? race_pit_vp() : 0);
    pit_update(in, dt);
    crew_step(dt);
    aid_context();
    {
        int n = 0, ri, rc = ai_count();
        PhysRival rivals[rc + 1];
        memset(rivals, 0, sizeof(rivals));
        /* The safety car, solid with Safety Car Collidable: immovable, it takes nothing back. */
        if (ai_sc_rival(&rivals[n])) n++;
        for (ri = 0; ri < rc; ri++) {
            if (ai_rival(ri, rivals[n].pos, rivals[n].rot, rivals[n].vel)) {
                rivals[n].id = ri;
                rivals[n].grid = AI_GRID_FIELD + ri;
                /* A remote car: its impulse fades with its state's age (spec_contact 6.2); its share goes to the network's
                   prediction of it (ai_push_impulse). 0 for every other car. */
                rivals[n].fade_cut = ai_rival_fade_cut(ri);
                rivals[n].box = ai_rival_box(ri, rivals[n].lo, rivals[n].hi, rivals[n].cg);
                n++;
            }
        }
        phys_set_rivals(rivals, n);
    }
    {
        uint64_t t0 = prof_now();
        /* The objects the player's pass wakes take the session's clock; its passes are the player's car's in the grid. */
        objects_set_clock(g_clock);
        g_obj_call_t0 = g_clock;
        phys_set_pass_grid(AI_GRID_PLAYER);
        phys_set_pass_front(spin_front_z(0));
        phys_dent_clock(g_clock);
        /* The re-simulation's recorder (netreplay.h): the call's environment and the car before it, then after it. */
        netreplay_call_begin(g_clock);
        phys_step(&p, dt);
        netreplay_call_end(&p, dt);
        prof_add(PROF_PLAYER, prof_now() - t0);
        /* ~Standing Water: the player's wheels of this step (applied at its end, step_field) */
        water_car_wheels_add(0, dt);
        g_steer_input = pl_ai() ? ai_player_steer_input() : stepin_steer();
        /* The launch control's sounds of the call (VS_LAUNCH_CONTROL_TOGGLE at the arming and the launch). */
        {
            int n = phys_take_launch_sounds();
            while (n-- > 0) sound_event(SOUND_EV_LAUNCH);
        }
    }
    fx_player(dt);
    /* Autopit missed the stall (spec_aides 7.3): the stop is called off, as after a service. */
    if (phys_take_stall_missed() && g_pit_state == PIT_APPROACH) g_pit_state = PIT_LEAVING;
    {
        /* The car the player struck takes the opposite impulse at its next step. */
        PhysReaction react[ai_count() + 1];
        int nr = phys_take_reactions(react, ai_count() + 1), k;
        for (k = 0; k < nr; k++) ai_push_impulse(react[k].id, react[k].impulse, react[k].point);
    }
    if (player_crash_recovery(dt)) player_removal();
    refresh_pose();
    follow_set(0);
    cameras_pending(dt);
    session_clock(dt);
    netreplay_call_after(g_clock);
    weather_step(dt);
    start_update();
    timing();
    steward_update(dt);
    step_field(dt);
    fx_record();
    objects_step(dt);
    track_animate(dt);
    {
        PhysImpact im;
        int bits;
        float heard[10];
        memset(heard, 0, sizeof(heard));
        while (phys_take_impact(&im)) {
            float v = im.impulse / g_mass;
            netreplay_contact(im.rec_kind);
            incident(&im, heard);
            if (g_lf_contacts && im.rec_kind == PHYS_REC_CAR) {
                /* Test word "lanefollow": every record of the player's pass with a car, whatever its impulse. */
                int k = snprintf(g_msg_notes + g_msg_notes_len, sizeof(g_msg_notes) - (size_t)g_msg_notes_len,
                                 "lanefollow: contact t %.3f J %.0f with ai%d\n", g_clock, im.impulse, im.rec_id);
                if (k > 0 && g_msg_notes_len + k < (int)sizeof(g_msg_notes)) g_msg_notes_len += k;
                else g_msg_notes[g_msg_notes_len] = 0;
            }
            /* Its dent (the HUD's place, the replay's message, the body) comes as every car's: dents_take. */
            if (v > 1.0f) replay_impact(g_clock, 0, im.point, v);
            {
                float js = hit_sound_j(&im);
                if (js > g_hit_j) {
                    g_hit_j = js;
                    g_hit_kind = hit_kind_of(im.surface);
                    memcpy(g_hit_pt, im.point, sizeof(g_hit_pt));
                }
            }
        }
        bits = phys_take_detached();
        if (bits & PHYS_PART_FWING) g_wing_gone[0] = 1;
        if (bits & PHYS_PART_RWING) g_wing_gone[1] = 1;
        /* The pieces themselves are objects now (objects.c), and the car is drawn without them (spin_set_parts_gone). */
        if (bits & (PHYS_PART_WHEEL * 15)) g_wheel_lost = 1;
    }
    car_sound(dt);
    ctl_second();
    /* Test word "mprpself": this machine's own windows replayed now and then (netreplay.h). */
    netreplay_self_frame(g_clock);
}

/* The camera of the view being drawn (race_offscreen_execute, race_draw_execute): each car's LOD and culling. */
static const float *g_x_eye, *g_x_target;

/* ---------- the frame's steps (main.c, simthread.c) ---------- */

/* Test word "simlog=N" (autotest.txt, main.c): the race's debug line (Y=) and every AI car's (aiN), every N steps of
   1/60 s counted from getting in, kept by the steps whatever thread runs them and written to log.txt by the main thread
   (race_simlog_take). Without the per-line times (us) they depend on the steps alone: the proof that the steps give the
   same on one core or two ("Simulation on several cores" in PORTING.md). */
void race_simlog(int every) {
    g_simlog_every = every;
}

static void simlog_add(const char *line) {
    char head[24];
    size_t a = (size_t)snprintf(head, sizeof(head), "sim %u ", g_simlog_step), b = strlen(line);
    if (g_simlog_len + a + b + 2 > g_simlog_cap) {
        size_t cap = (g_simlog_cap ? 2 * g_simlog_cap : 16384) + a + b + 2;
        char *p = realloc(g_simlog_buf, cap);
        if (!p) return;
        g_simlog_buf = p;
        g_simlog_cap = cap;
    }
    memcpy(g_simlog_buf + g_simlog_len, head, a);
    memcpy(g_simlog_buf + g_simlog_len + a, line, b);
    g_simlog_len += a + b;
    g_simlog_buf[g_simlog_len++] = '\n';
    g_simlog_buf[g_simlog_len] = 0;
}

static void simlog_step(void) {
    static char line[1600 + 24 * GAME_FIELD_MAX];
    int k, n;
    if (g_simlog_every <= 0 || !g_active || !g_driving) return;
    if (++g_simlog_step % (unsigned)g_simlog_every) return;
    g_dbg_no_time = 1;
    if (race_flag_debug(line, sizeof(line))) simlog_add(line);
    g_dbg_no_time = 0;
    n = ai_count();
    for (k = 0; k < n; k++) {
        if (ai_debug_line(k, line, sizeof(line))) simlog_add(line);
    }
}

void race_simlog_take(void (*emit)(const char *line)) {
    char *p = g_simlog_buf, *e;
    /* The relocations' journal (ai_reloc_note), whatever simlog. */
    ai_reloc_take(emit);
    /* Toggle AI Control's switches and state (test log). */
    if (g_ai_notes_len) {
        char *q = g_ai_notes, *f;
        while ((f = strchr(q, '\n')) != 0) {
            *f = 0;
            emit(q);
            q = f + 1;
        }
        g_ai_notes_len = 0;
        g_ai_notes[0] = 0;
    }
    /* The steward's night check (spec_phares 4). */
    if (g_light_notes_len) {
        char *q = g_light_notes, *f;
        while ((f = strchr(q, '\n')) != 0) {
            *f = 0;
            emit(q);
            q = f + 1;
        }
        g_light_notes_len = 0;
        g_light_notes[0] = 0;
    }
    /* The session's messages. */
    if (g_msg_notes_len) {
        char *q = g_msg_notes, *f;
        while ((f = strchr(q, '\n')) != 0) {
            *f = 0;
            emit(q);
            q = f + 1;
        }
        g_msg_notes_len = 0;
        g_msg_notes[0] = 0;
    }
    if (!g_simlog_len || !p) return;
    while (*p && (e = strchr(p, '\n')) != 0) {
        *e = 0;
        emit(p);
        p = e + 1;
    }
    g_simlog_len = 0;
    g_simlog_buf[0] = 0;
}

/* The frame's steps of 1/60 s; button presses act on the first one only. The same code on the main thread (a serial
   frame) and on the simulation thread (simthread.c). */
static int g_test_slow_us;

/* Test word "simslow=N" (main.c): each step sleeps N microseconds, on the thread that runs it. */
void race_test_slow(int us) {
    g_test_slow_us = us;
}

void race_run_steps(const RaceInput *first, int steps) {
    RaceInput in = *first;
    int k;
    if (g_active && g_driving && g_rp_instant) {
        /* An instant replay moves once a frame, by the frame's time (rp_frame_time); the session waits. */
        float dt = rp_frame_time(steps);
        if (dt > 0) race_update(&in, dt);
        if (g_rp_instant) {
            if (steps > 0) rp_pass();
            stepin_frame_end();
            return;
        }
        /* Over in this frame: the session goes on with the frame's steps, the presses taken. */
        in.driving_cameras = in.swingman_camera = in.onboard_cameras = in.tracking_cameras = in.spectator_cameras = 0;
    }
    for (k = 0; k < steps; k++) {
        /* The game time of the step's passes (their commands, stepin.h). */
        stepin_step(k);
        race_update(&in, 1.0f / 60.0f);
        if (g_active && !g_rp_replay_mode) {
            /* The player car's driving time above 1 m/s (sub_4625A0): its own control, else another's. */
            float v = phys_speed();
            if (v * v > 1.0f) {
                if (g_driving) g_drive_own += 1.0f / 60.0f;
                else g_drive_other += 1.0f / 60.0f;
            }
            /* The distance the car went in the weekend (+15568, the career's MetersDriven). */
            g_weekend_m += fabsf(v) / 60.0f;
        }
        if (g_test_slow_us > 0) thread_sleep_us((unsigned)g_test_slow_us);
        simlog_step();
        in.driving_cameras = in.swingman_camera = in.onboard_cameras = in.tracking_cameras = in.spectator_cameras = 0;
        in.headlights = in.speed_limiter = in.reset = in.shift = 0;
        in.pit_request = in.starter = in.ignition = 0;
        in.select_gear = PHYS_NO_GEAR;
        if (k == 0) {
            /* The commands read once a frame (modes PRESS and REPEAT) act on the first step; the held ones stay. */
            int c;
            for (c = 0; c < RACE_COMMANDS; c++) {
                if (controls_mode(c) != CTL_MODE_HOLD) in.cmd_on[c] = 0;
            }
        }
    }
    /* The effects of the frame after its steps (spec_effets 8.1: the skids at every frame; an instant replay runs its
       own). */
    if (steps > 0 && g_active && g_driving && !g_rp_instant && !g_rp_replay_mode) fx_frame((float)steps / 60.0f, g_clock);
    /* The replay's pass of the frame (sub_4527B0). */
    if (steps > 0) rp_pass();
    /* The end of the frame's world loop: the lead of the next frame's aimed instants (stepin.h). */
    stepin_frame_end();
}

/* A frame may run its steps beside the drawing (simthread.h): the race is driven, no replay plays, no Restart Race
   command waits (it reloads the session), and the last frame drew this state (the views' preparation reads the state
   the drawing of the last frame read, at the same clock). */
int race_parallel_ok(const RaceInput *in) {
    return g_active && g_driving && !g_rp_instant && !g_rp_replay_mode && !rp_on() && !in->reset && !g_exit_menu;
}

/* ---------- Pause and Time Acceleration (spec_commandes 11.2, 11.3; read by the main loop, main.c) ---------- */

/* Pause (sub_4634E0): the session paused or going on, its sounds with it; at the end "PAUSED" goes (exactly). A
   multiplayer event cannot be paused ("A multiplayer event can not be paused"): the port has none. A file played back is
   a stage, frozen already: nothing to pause. */
void race_pause_command(void) {
    if (!g_active || g_rp_replay_mode) return;
    /* A multiplayer session (spec_multijoueur 8.7, sub_48F620): "A multiplayer event can not be paused". */
    if (net_active() && !g_paused) {
        hud_message(lang_tr("A multiplayer event can not be paused"), 0);
        return;
    }
    g_paused = !g_paused;
    sound_pause_car(g_paused);
    if (!g_paused) hud_message_remove(lang_tr("PAUSED"));
}

int race_paused(void) {
    return g_active && g_paused;
}

/* Step 5: the dedicated server's pause while no human is in the session (Pause While Zero Players, spec_multijoueur
   8.6): the session's clock stops as by the Pause command, which a multiplayer event refuses to a player. */
void race_server_pause(int on) {
    if (!g_active || g_rp_replay_mode || (on != 0) == (g_paused != 0)) return;
    g_paused = on != 0;
    sound_pause_car(g_paused);
}

/* The session's end on its clock outside a race (its green at 30 s, its end 30 s + its length: session_clock), 0 none
   (a race, a test day, a session without a length); the race's time since its green (0 before it). */
double race_session_end(void) {
    const Session *s;
    if (!g_active || !g_session_count) return 0;
    s = session();
    return s->kind != SES_RACE && s->kind != SES_TEST && s->seconds > 0 ? GREEN_DELAY + s->seconds : 0;
}

double race_since_green(void) {
    return g_active && g_green && race_session_is_race() ? g_clock - g_green_time : 0;
}

/* The Pause command's own condition (sub_48F620; spec_commandes 11.2): at the monitor a race cannot be paused from its
   green to its end (the toggle needs a session that is not a race, a phase before the green's 5, or the player in the
   car); the loss of the focus pauses through race_pause_command without it. */
int race_pause_command_ok(void) {
    return g_active && !(!g_driving && race_session_is_race() && game_phase() >= 5);
}

double race_clock(void) {
    return g_active ? g_clock : 0;
}

/* Every frame in the car while paused, the menu of Escape closed: "PAUSED" posted again, so it stays shown. */
void race_pause_frame(void) {
    if (g_active && g_paused && !g_exit_menu) hud_message(lang_tr("PAUSED"), 3);
}

/* A paused frame runs no step; the rendering and the cameras go on: the five camera commands and the looks of the frame
   are taken here, on the main thread, before the views are prepared (what the first step would have done). */
void race_paused_input(const RaceInput *in) {
    if (!g_active || !g_driving || g_rp_instant) return;
    g_rear_look = in->look_yaw > 3.0f;
    if (in->driving_cameras && !camera_director_armed()) press_driving();
    if (in->onboard_cameras && !camera_director_armed()) press_onboard();
    if (in->swingman_camera && !camera_director_armed()) press_swingman();
    if (in->spectator_cameras && !camera_director_armed()) press_spectator();
    if (in->tracking_cameras && !camera_director_armed()) press_tracking();
    g_look_yaw = in->look_yaw + in->look_x * 2.6f;
    looks_of(in);
    g_look_pitch = in->look_y * 0.6f;
}

/* The monitor's frame (spec_cameras 1.4, 4.1): the rear look of the watched car's cameras, the player out of the car
   (the vehicle cameras' update reads the looks whatever the page, sub_4390B0). */
void race_monitor_look(int rear) {
    if (!g_active || g_driving) return;
    g_rear_look = rear != 0;
    g_look_yaw = rear ? 3.14159f : 0.0f;
}

/* Ctrl+G, a fixed key of the game's main loop (sub_48F620, sub_48E3B0): 0.12 from 1, 1 from anything else. */
void race_time_slow_command(void) {
    /* None in a multiplayer session (spec_multijoueur 8.7: the scale set back to 1). */
    if (net_active()) {
        g_time_acc = 1.0f;
        return;
    }
    g_time_acc = g_time_acc == 1.0f ? 0.12f : 1.0f;
}

/* Time Acceleration (sub_48E3B0): 30 from 1, 1 from anything else. No message. */
void race_time_acc_command(void) {
    /* None in a multiplayer session (spec_multijoueur 8.7, spec_commandes 11.3: the scale set back to 1 at every frame). */
    if (net_active()) {
        g_time_acc = 1.0f;
        return;
    }
    g_time_acc = g_time_acc == 1.0f ? 30.0f : 1.0f;
}

float race_time_acc(void) {
    return g_time_acc;
}

/* The scale of this frame's game time (spec_perf 2.2: game time = real time x scale, at most 0.5 s): the playback mode, a
   file played back or an instant replay, sets the scale back to 1 at every frame (sub_48F620 with dword_7508EC = 2, as a
   network event would; spec_commandes 22.5), so that Time Acceleration pressed there does nothing and the session goes
   on at x1 after an instant replay (until 23 November 2026 the port kept the scale for afterwards); an instant replay
   plays on real time, the session it paused staying still; a paused session takes none. */
float race_frame_scale(void) {
    if (g_active && (g_rp_replay_mode || g_rp_instant)) g_time_acc = 1.0f;
    if (g_active && g_rp_instant) return 1.0f;
    if (g_active && g_paused) return 0;
    return g_time_acc;
}

static void draw_posed(const float pos[3], const float rot[9], const SpinWheels *wheels, int ghost) {
    if (g_x_eye) {
        spin_set_camera(g_x_eye, g_x_target);
    }
    {
        uint64_t t0 = prof_now();
        spin_draw_car(pos, rot, wheels, ghost);
        prof_add(PROF_DRAW_CARS, prof_now() - t0);
        prof_count(PROFC_CARS, 1);
    }
}

/* Cars drawn this frame (spec_perf 3.1), the same for every view: the N nearest to the watched car, N = Max Visible
   Vehicles (+ Extra Visible Vehicles on a trackside camera, 105 at most) x Auto Detail Framerate's f, at least 6.
   Past N: distance to the watched car, the world z of the gap / 4 for a car behind the camera's axis (as read
   in the exe), x 3 for a car parked at its garage, - 5 m for a car drawn last frame; visible below the (N+1)th
   smallest. All are drawn while the field is within N. */
static unsigned char g_ai_vis[GAME_OPPONENTS_MAX], g_ai_was[GAME_OPPONENTS_MAX];
static int g_player_vis = 1, g_player_was = 1;

static float vis_dist(const float p[3], const float cam_dir[3], int was, int parked) {
    float d[3] = {p[0] - g_fpos[0], p[1] - g_fpos[1], p[2] - g_fpos[2]}, r;
    if (d[0] * cam_dir[0] + d[1] * cam_dir[1] + d[2] * cam_dir[2] < 0) d[2] *= 0.25f;
    r = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (parked) r *= 3.0f;
    if (was) r -= 5.0f;
    return r;
}

static void select_visible(void) {
    float mx = settings_value("Max Visible Vehicles", 20.0f), ex = settings_value("Extra Visible Vehicles", 105.0f);
    int n = ai_count(), N0, N, total, i, j;
    float d[n + 1], sorted[n + 1], cam_dir[3], thr;
    if (mx < 6.0f) mx = 6.0f;
    if (mx > 105.0f) mx = 105.0f;
    if (ex < 0) ex = 0;
    if (ex > 105.0f) ex = 105.0f;
    N0 = (int)mx;
    if (g_camera == CAM_TRACKSIDE) N0 = (int)sim_fminf(105.0f, mx + ex);
    N = (int)((float)N0 * track_detail_factor());
    if (N < 6) N = 6;
    total = n + 1;
    if (total <= N) {
        for (i = 0; i < n; i++) g_ai_vis[i] = g_ai_was[i] = 1;
        g_player_vis = g_player_was = 1;
        return;
    }
    for (i = 0; i < 3; i++) cam_dir[i] = g_view_valid ? g_view_target[i] - g_view_eye[i] : 0;
    for (i = 0; i < n; i++) {
        float p[3], r[9];
        car_ai_pose(i, p, r);
        d[i] = g_follow_ai == i ? 0 : vis_dist(p, cam_dir, g_ai_was[i], car_ai_parked(i));
    }
    {
        float sp[3], sr[9];
        player_shown(sp, sr);
        d[n] = g_follow_ai < 0 ? 0 : vis_dist(sp, cam_dir, g_player_was, 0);
    }
    memcpy(sorted, d, sizeof(float) * (size_t)(n + 1));
    for (i = 1; i <= n; i++) {
        for (j = i; j > 0 && sorted[j - 1] > sorted[j]; j--) {
            float t = sorted[j];
            sorted[j] = sorted[j - 1];
            sorted[j - 1] = t;
        }
    }
    thr = sorted[N];
    for (i = 0; i < n; i++) g_ai_vis[i] = g_ai_was[i] = (unsigned char)(g_follow_ai == i || d[i] < thr);
    g_player_vis = g_player_was = g_follow_ai < 0 || d[n] < thr;
}

/* ---------- the views: prepared, then drawn (simthread.h, "Simulation on several cores" in PORTING.md) ----------
   race_offscreen_prepare and race_draw_prepare read the race, the AI and the physics into g_dp (the cars to draw, the
   cameras, the instruments) while the steps do not run; race_offscreen_execute and race_draw_execute draw from g_dp, the
   models and the track alone, so that the next frame's steps may run beside them on another core. race_offscreen and
   race_draw do both at once, in the same order as before. */
typedef struct DrawCar {
    float pos[3], rot[9];
    SpinWheels wheels;
    char dir[PATH_CAP], paint[64];
    int ai, body, head, rain, reverse, parked, backfire, driver_out;
    unsigned gone; /* its pieces knocked off (PHYS_GONE_* bits) */
    float brake, steer;
    float disc_t[4]; /* its discs' temperatures, for their glow (spec_objets_etat 7) */
    float glow[4];   /* in a replay, the glows its compact state recorded (glow_on) */
    int glow_on;
} DrawCar;

/* A piece knocked off a car (its object, objects.c), as the frame draws it: its car (AI index, -1 ours, -2 the safety
   car), the car's model, the piece (PHYS_GONE_* bit), a shadow of its own, its pose. */
typedef struct DrawPiece {
    float pos[3], rot[9];
    int ai, body, bit, shadow;
    int half; /* ~Part Torn Off By The Air: the piece's half (1, 2) this object is, 0 the whole piece */
    unsigned gone; /* its car's pieces knocked off (~Part Needs A Support: what rested on them goes with their objects) */
} DrawPiece;
/* An AI car's livery for its pieces (the car itself may be out of the frame's list). */
typedef struct DrawLivery {
    char dir[PATH_CAP], paint[64];
    int ok;
} DrawLivery;

/* An AI car's headlights shown (spec_phares 3, 7): the recorded ones in a replay; else the AI's rule, whose last step
   puts them off while its engine stands still at its place or without its driver (sub_5976B0: engine speed 0 and
   within 2 m of its garage, or the driver gone, spec_replacements 8.3). */
static int car_ai_head(int i) {
    ReplayView v;
    AiDash d;
    if (rp_view(i, &v)) return v.headlights;
    if (ai_dash(i, &d) && !(d.rpm > 0.0f) && (ai_in_garage(i) || ai_driver_out(i))) wfx_ai_force_off(i);
    return wfx_ai_headlights(i);
}

static int car_ai_reverse(int i) {
    ReplayView v;
    AiDash d;
    if (rp_view(i, &v)) return v.gear < 0;
    return ai_dash(i, &d) && d.gear < 0;
}


static struct {
    /* The cars, read once per frame: the same for every view (spec_perf 3.1). */
    int ncars, car_room;
    DrawCar *car;      /* car_room of them: grown to the session's field (capture_cars) */
    int sc_on, sc_body;
    int sc_warn;       /* its warning lights: it leads (spec_circuits 11.3) */
    float sc_pos[3], sc_rot[9], sc_disc[4];
    SpinWheels sc_wheels;
    char sc_dir[PATH_CAP], sc_paint[64];
    /* The pieces knocked off (piece_room of them, grown), the AI cars' liveries for them (lv_room). */
    int npieces, piece_room, lv_room;
    DrawPiece *piece;
    DrawLivery *lv;
    unsigned player_gone, sc_gone;
    int player_vis, player_watched;
    float player_pos[3], player_rot[9];
    SpinWheels player_wheels;
    SpinCarState player_state;
    /* race_offscreen's part: the instruments' picture, the rear view. */
    int instr, inside, mirror;
    GlTarget *mirror_t;
    float mirror_eye[3], mirror_target[3], mirror_up[3], mirror_lens[4];
    /* g7: the watched car's display mode (spec_retros_cockpit 3: 0 outside, 1 cockpit, 2 TV cockpit, 3 nosecam), the
       followed AI car (-1 the player's), the main view drawn with the rear view's switches (looking back), and the
       virtual mirrors to draw over the picture (their Rearview; 0 none). */
    int disp_mode, watch_ai, look_rear, vmirror;
    /* race_draw's part: the view, its lens, the monitor's watched car; shadows_done: the frame's shadow maps are made
       for this view (shadow_maps_exec). */
    int view, attached, cockpit_view, have_up, mon_watch, mon_cockpit, shadows_done;
    float speed; /* the followed car's speed (m/s): the drops on the screen (sky.h) */
    float x, y, w, h, eye[3], target[3], up[3], lens[2], range[2];
    /* The box outline of the frame (spec_stands 8.7): its four segments' ends, its colour. */
    int outline_on;
    float outline[8][3], outline_rgb[3];
} g_dp;

#define CREW_BEHIND_EYE 0.35f /* m behind the driver's eye: where an open-wheeler's fuel man plugs (port's choice) */
#define CREW_SHOULDER 0.25f   /* m under the driver's eye: the chassis' side there is the filler's (port's choice) */
#define CREW_SHOULDER_HALF 0.30f /* m: the driver's shoulder from his eye's line; the filler no farther out (port's choice) */
/* The car's own measures for its crew (crew.h CrewView; the player's car: body 0, an AI car: its body, ~AI Pit Crews):
   where it is drawn (Pp, Rr) and its model's wheels, box, kind and filler point; eye_in its driver's eye (the cockpit
   file's Eyepoint); ai: the AI car's index, -1 the player's car (~Pit Crew Stock Cars reads its vehicle). */
static void crew_view_car(CrewView *v, int body, const float Pp[3], const float Rr[9], const float *eye_in, int ai) {
    int w;
    /* ~Pit Crew Car Kind: the car's kind from its model, its driver's eye from its front wheels (both in the model's
       frame, as spin measures the wheels), the chassis' half width 0.35 m behind the eye (CREW_BEHIND_EYE) */
    v->kind = -1;
    v->body_hw = -1.0f;
    {
        /* each wheel's centre on the car in the world: the car's placement (as spin_draw_car makes it) at the model's
           wheel centre */
        float c[3], rad;
        v->hubw_ok = 1;
        for (w = 0; w < 4; w++) {
            float *M = v->hubw[w];
            if (!spin_body_wheel_geom(body, w, c, &rad)) {
                v->hubw_ok = 0;
                break;
            }
            M[0] = Rr[0], M[1] = Rr[1], M[2] = Rr[2], M[3] = 0;
            M[4] = Rr[3], M[5] = Rr[4], M[6] = Rr[5], M[7] = 0;
            M[8] = Rr[6], M[9] = Rr[7], M[10] = Rr[8], M[11] = 0;
            M[12] = Pp[0] + Rr[0] * c[0] + Rr[3] * c[1] + Rr[6] * c[2];
            M[13] = Pp[1] + Rr[1] * c[0] + Rr[4] * c[1] + Rr[7] * c[2];
            M[14] = Pp[2] + Rr[2] * c[0] + Rr[5] * c[1] + Rr[8] * c[2];
            M[15] = 1;
        }
        /* the car as drawn and its box: the men keep out of it */
        if (spin_body_car_box(body, v->box_lo, v->box_hi)) {
            float *M = v->car_m;
            M[0] = Rr[0], M[1] = Rr[1], M[2] = Rr[2], M[3] = 0;
            M[4] = Rr[3], M[5] = Rr[4], M[6] = Rr[5], M[7] = 0;
            M[8] = Rr[6], M[9] = Rr[7], M[10] = Rr[8], M[11] = 0;
            M[12] = Pp[0], M[13] = Pp[1], M[14] = Pp[2], M[15] = 1;
            v->box_ok = 1;
        }
        /* each wheel's size and nut (its model), for the wheel men's hands and gun */
        v->tyre_ok = v->hubw_ok;
        for (w = 0; w < 4 && v->tyre_ok; w++) {
            v->tyre_ok = spin_body_wheel_geom(body, w, c, &v->tyre_r[w]) && spin_body_wheel_shape(body, w, &v->tyre_hw[w], &v->tyre_nut[w]);
        }
    }
    if (port_on(PORT_PIT_CREW_CAR_KIND)) {
        float lf[3], rf[3], r0, r1, eye[3];
        v->kind = spin_body_car_kind(body);
        if (v->kind >= 0 && spin_body_wheel_geom(body, 0, lf, &r0) && spin_body_wheel_geom(body, 1, rf, &r1)) {
            memcpy(eye, eye_in, sizeof(eye));
            for (w = 0; w < 3; w++) v->eye[w] = eye[w] - 0.5f * (lf[w] + rf[w]);
            /* the chassis by the driver's shoulders: from 0.25 m under the eye up (CREW_SHOULDER) */
            v->body_hw = spin_body_half_width_of(body, eye[2] + CREW_BEHIND_EYE, eye[1] - CREW_SHOULDER, v->body_profile, sizeof(v->body_profile));
            /* the measure takes the widest body there (sidepods, mirrors): the filler is by the driver's shoulder at most */
            if (v->body_hw < 0 || v->body_hw > fabsf(eye[0]) + CREW_SHOULDER_HALF) v->body_hw = fabsf(eye[0]) + CREW_SHOULDER_HALF;
            {
                /* The filler point on the body (model frame, the car's right, x < 0): an open-wheeler's behind the
                   driver at the chassis' side (above); a closed car's over the front of its rear wheel (the rear
                   tyre's front edge), at the body's side there; its height the body's top within 0.10 m inside that
                   side. Then in the world, on both sides (the model is taken as symmetric). */
                float rr[3] = {0, 0, 0}, rr_r = 0, fx = -1.0f, fy, fz = 0, hw, nut;
                if (v->kind == 1) {
                    fz = eye[2] + CREW_BEHIND_EYE;
                    fx = v->body_hw;
                } else if (spin_body_wheel_geom(body, 3, rr, &rr_r) && spin_body_wheel_shape(body, 3, &hw, &nut)) {
                    fz = rr[2] - rr_r;
                    fx = spin_body_side_of(body, fz);
                    if (fx < 0) fx = fabsf(rr[0]) + hw;
                }
                if (fx > 0) {
                    int sd;
                    fy = spin_body_top_of(body, fz, fx - 0.10f, fx);
                    if (fy < -1e29f) fy = v->kind == 1 ? eye[1] - CREW_SHOULDER : rr[1] + rr_r;
                    for (sd = 0; sd < 2; sd++) {
                        float x = sd ? -fx : fx;
                        int k;
                        for (k = 0; k < 3; k++) v->filler_w[sd][k] = Pp[k] + Rr[k] * x + Rr[3 + k] * fy + Rr[6 + k] * fz;
                    }
                    /* the same point on the car itself, from the middle of its front wheels (model axes, z back): the crew
                       places its fuel man by it before the service too, never by the car's place in the world */
                    v->filler_rel[0] = fx;
                    v->filler_rel[1] = fy - 0.5f * (lf[1] + rf[1]);
                    v->filler_rel[2] = fz - 0.5f * (lf[2] + rf[2]);
                    v->filler_ok = 1;
                }
            }
        } else {
            v->kind = -1;
        }
        /* a stock car (~Pit Crew Stock Cars): its fuel man's filler as a closed car's (above), its own set and pace */
        v->kind = crew_stock_of(v->kind, ai);
    }
}

/* The animated crew (a port feature, crew.h CrewView.front): the garage's front along a stall, from the stall's own
   geometry: its mark and its axis (track_pit), the side of its garage (its garage spot, garage_left_of), and the track's
   walls (track_collide: the faces the cars collide with, the garages' fronts and pillars among them). For each ray, at
   CREW_FRONT_FROM - k x CREW_FRONT_STEP m ahead of the mark, CREW_FRONT_HIGH m above it, the distance from the stall's
   centre line across to the first face met towards the garage within CREW_FRONT_REACH m (-1 none: an open garage door,
   no building). Nothing is read by name; nothing of the simulation is read or written (the track's geometry only).
   Made once a call (a crew is called at most once a stop): 65 rays, the time in us. */
static unsigned crew_front_fill(float out[CREW_FRONT_N], const float spos[3], float syaw, int garage_left) {
    uint64_t t0 = prof_now();
    float across[3] = {sim_cosf(syaw), 0.0f, -sim_sinf(syaw)}, back[3] = {sim_sinf(syaw), 0.0f, sim_cosf(syaw)};
    float side = garage_left ? 1.0f : -1.0f;
    int k, c;
    for (k = 0; k < CREW_FRONT_N; k++) {
        float ahead = CREW_FRONT_FROM - (float)k * CREW_FRONT_STEP, a[3], b[3], t = 0.0f, n[3];
        for (c = 0; c < 3; c++) {
            a[c] = spos[c] - back[c] * ahead + (c == 1 ? CREW_FRONT_HIGH : 0.0f);
            b[c] = a[c] + across[c] * side * CREW_FRONT_REACH;
        }
        out[k] = track_collide(a, b, &t, n, 0) ? t * CREW_FRONT_REACH : -1.0f;
    }
    return (unsigned)(prof_now() - t0);
}

/* The port's animated pit crew (crew.h): what this stop gives it, read only (no draw, no state of the race changes). The
   jacks' windows are pit_jacks' (sub_563220): each wheel up once its lifts are full, down when the first of them drops,
   none after the jacks' time, held longer by the minimum stop (pit_min_stop); the fuel's flow as pit_update fills the
   tank; the stop/go alone as pit_update decides it (with Smart Pitcrew when the penalty is really served, otherwise when
   it is chosen, unless StopGoSimultaneous); the call and the approach as crew_step took them. */
static void crew_view_fill(CrewView *v, int st, int shown, int drawn, int served, const float car[12]) {
    float spos[3], syaw;
    int w;
    memset(v, 0, sizeof(*v));
    v->shown = shown;
    v->drawn = drawn;
    v->state = st;
    v->now = g_clock;
    memcpy(v->livery, g_crew_lv, sizeof(v->livery));
    v->approach = -1.0f;
    v->away = -1.0f;
    v->garage_dist = -1.0f;
    v->kind = -1;
    v->near = 1;
    v->call = g_crew.shown ? g_crew.t_show : -1.0f;
    v->app = g_crew.shown ? g_crew.t_app : -1.0f;
    if (!shown || !track_pit(stall_pit(), spos, &syaw)) {
        v->shown = 0;
        return;
    }
    v->stall[0] = sim_cosf(syaw);
    v->stall[2] = -sim_sinf(syaw);
    v->stall[4] = 1.0f;
    v->stall[6] = sim_sinf(syaw);
    v->stall[8] = sim_cosf(syaw);
    memcpy(v->stall + 9, spos, sizeof(spos));
    memcpy(v->car, served ? car : v->stall, 12 * sizeof(float));
    {
        /* the wheels' centres from R, car axes */
        PhysRival r;
        float q[2];
        memset(&r, 0, sizeof(r));
        phys_state_rival(0, &r);
        phys_aiw_q(spin_front_z(0), q);
        for (w = 0; w < 4; w++) {
            v->wheel[w][0] = r.wc[w][0] - q[0];
            v->wheel[w][1] = r.wc[w][1];
            v->wheel[w][2] = r.wc[w][2] - q[1];
        }
    }
    {
        /* the garage's side: its spot across the stall's x axis (the car's left) */
        float g[3], gy;
        if (track_garage(stall_pit(), g_spawn_spot >= 0 ? g_spawn_spot : 0, g, &gy)) {
            SlotOffset go;
            v->garage_left = (g[0] - spos[0]) * v->stall[0] + (g[2] - spos[2]) * v->stall[2] > 0.0f;
            if (g_crew.front_at != g_crew.t_show) {
                /* the stall's garage front, once a call */
                unsigned us = crew_front_fill(g_crew.front, spos, syaw, v->garage_left);
                float best = -1.0f, at = 0.0f;
                for (w = 0; w < CREW_FRONT_N; w++) {
                    if (g_crew.front[w] >= 0.0f && (best < 0.0f || g_crew.front[w] < best)) {
                        best = g_crew.front[w];
                        at = CREW_FRONT_FROM - (float)w * CREW_FRONT_STEP;
                    }
                }
                g_crew.front_at = g_crew.t_show;
                g_crew.front_ok = 1;
                {
                    /* port tool (journal): the front at the mark, and the nearest one along the rays */
                    char line[240];
                    float mark = g_crew.front[(int)(CREW_FRONT_FROM / CREW_FRONT_STEP + 0.5f)];
                    snprintf(line, sizeof(line), "pitcrew: crew 0: the stall's garage front (%d rays, %u us): %.2f m across at the mark, the nearest %.2f m "
                             "across %.2f m %s it (-1: no wall within %.0f m)", CREW_FRONT_N, us, mark, best, at < 0 ? -at : at, at < 0 ? "behind" : "ahead of",
                             CREW_FRONT_REACH);
                    ai_note(line);
                }
            }
            memcpy(v->front, g_crew.front, sizeof(v->front));
            v->front_ok = g_crew.front_ok;
            /* the car on its garage spot (the AI parks it there after its stop, or Escape puts it back): its R from
               the spot */
            slot_offset(g, gy, &go);
            v->garage_dist = go.dist;
        }
    }
    {
        SlotOffset o;
        slot_offset(spos, syaw, &o);
        if (st == 2) v->approach = o.dist3;
        /* the car's place now: the men go back once it has left the stall */
        v->away = fabsf(o.dist3);
    }
    /* the fuel tank (HDV FuelTankPos): the fuel man's filler point, Anchor=Filler */
    for (w = 0; w < 3; w++) v->tank[w] = phys_hdv("GENERAL", "FuelTankPos", w, 0.0f);
    {
        /* the car's own measures, its driver's eye the cockpit's (crew_view_car) */
        float eye[3];
        cockpit_eyepoint(eye);
        crew_view_car(v, 0, g_dp.player_pos, g_dp.player_rot, eye, -1);
    }
    {
        /* The tyres the stop will change, known at the request (the crew carries the new wheels out before the service):
           the player's pit menu as the service reads it (each tyre line's compound, DamagedTiresOnly), or, the AI
           driving his car, as race.c gives it to the AI's stop (ai_player_pit_plan: the lines chosen). */
        int l, k;
        v->plan_mask = 0;
        for (l = PL_TIRES; l <= PL_RR; l++) {
            if (pl_ai()) {
                if (g_pl[l].visible && g_pl[l].option > 0) v->plan_mask |= k_pl_wheels[l];
                continue;
            }
            if (pl_compound_of(l, g_pl[l].option) < 0) continue;
            for (k = 0; k < 4; k++) {
                if (!((k_pl_wheels[l] >> k) & 1)) continue;
                if (pitmenu("DamagedTiresOnly", 0, 0) && !phys_tyre_damaged(k)) continue;
                v->plan_mask |= 1 << k;
            }
        }
        v->plan_ok = 1;
    }
    v->started = served;
    if (!served) {
        int chosen = g_pl[PL_STOPGO].count > 1 && g_pl[PL_STOPGO].option == 0;
        int stopgo = chosen && pen_count(PEN_STOP_GO) > 0 && g_pit_green;
        v->stopgo = (settings_value("Smart Pitcrew", 1) > 0.5f ? stopgo : chosen) && !pitmenu("StopGoSimultaneous", 0, 0);
        return;
    }
    if (g_pit_ai_stop) {
        /* The AI's service of the player's car (pit_ai_object): its clocks, its fuel's flow and its jacks are the AI's
           (ai.c), not the player's service's. */
        AiPlayerStop s;
        v->t0 = g_pit_t0;
        v->release = g_pit_release;
        v->fuel0 = 0;
        v->fuel1 = -1.0f;
        if (ai_player_stop_view(&s) && s.flow && s.rate > 0 && s.to > s.from + 0.05f) {
            v->fuel0 = s.flow_t0;
            v->fuel1 = s.flow_t0 + (s.to - s.from) / s.rate;
        }
        if (!ai_player_crew_jacks(v->up, v->down)) {
            for (w = 0; w < 4; w++) {
                v->up[w] = 0;
                v->down[w] = 0;
            }
        } else {
            for (w = 0; w < 4; w++) {
                if (!(v->down[w] > v->up[w])) v->up[w] = v->down[w] = 0;
            }
        }
        return;
    }
    v->stopgo = g_pit_stopgo && !g_pit_service;
    v->t0 = g_pit_t0;
    v->release = g_pit_release;
    v->fuel0 = g_pit_fuel_t0;
    v->fuel1 = g_pit_fuel_t0 - 1.0f;
    if (g_pit_service && g_pit_fuel_to > g_pit_fuel_from + 0.05f && g_pit_fuel_rate > 0)
        v->fuel1 = g_pit_fuel_t0 + (g_pit_fuel_to - g_pit_fuel_from) / g_pit_fuel_rate;
    if (g_pit_service) {
        int lifted[4];
        pit_windows(v->up, v->down, lifted);
        for (w = 0; w < 4; w++) {
            if (v->down[w] > v->up[w] && g_pit_hold[w] > v->down[w]) v->down[w] = g_pit_hold[w];
        }
    }
}

int race_net_stop(AiCrewStop *s) {
    CrewView v;
    int st = stop_state(), w;
    memset(s, 0, sizeof(*s));
    s->call = s->app = -1.0f;
    s->t0 = s->until = -1.0f;
    s->flow_end = -1.0f;
    if (!g_active || g_rp_replay_mode || !g_crew.shown || !g_crew.called || st == 0) return 0;
    crew_view_fill(&v, st, 1, 0, g_crew.served, g_crew.car);
    if (!v.shown) return 0;
    /* the request and the lane (1, 2): the crew out and waiting, as an AI car's in the lane for its stall */
    s->heading = st == 1 || st == 2;
    s->stop = st == 3;
    s->call = v.call;
    s->app = v.app;
    s->plan = v.plan_mask;
    s->stopgo = v.stopgo;
    if (v.started) {
        s->t0 = v.t0;
        s->until = v.release;
        s->flow_t0 = v.fuel0;
        s->flow_end = v.fuel1;
        for (w = 0; w < 4; w++) {
            s->up[w] = v.up[w];
            s->down[w] = v.down[w];
        }
    }
    return 1;
}

/* A car's wheels in its crew's hands (crew.h crew_wheel_carry) into its SpinWheels: drawn where the crew holds them or put
   them down, each place the wheel's centre frame in the world, its car-space vertices from the model's wheel centre; a
   wheel put down on the track's ground (its own extent down along its axle). body: the car's model (0 the player's). */
static void crew_wheels(int slot, int body, SpinWheels *wh, int shown) {
    static unsigned rest_said; /* port tool: the player's wheels the journal saw resting this stop (bit per corner and place) */
    int c, k;
    if (!shown && slot == 0) rest_said = 0;
    for (c = 0; c < 4; c++) {
        float places[2][16], ground[2][2], g[3], rad, hw, nut;
        int n = crew_active() && shown ? crew_wheel_carry(slot, c, places, ground, &wh->carry_hide[c]) : 0;
        /* in an instant replay the car drawn is the replay's, with its own wheels; the men's stand as they were */
        if (!crew_active() || !shown || g_rp_instant) wh->carry_hide[c] = 0;
        wh->carry_n[c] = 0;
        if (!n || !(slot == 0 ? spin_wheel_geom(c, g, &rad) : spin_body_wheel_geom(body, c, g, &rad))) continue;
        if (!(slot == 0 ? spin_wheel_shape(c, &hw, &nut) : spin_body_wheel_shape(body, c, &hw, &nut))) hw = 0;
        for (k = 0; k < n; k++) {
            float *o = wh->carry[c][k], gy;
            memcpy(o, places[k], sizeof(places[k]));
            if (ground[k][1] > 0 && track_height_draw(o[12], o[14], o[13] + 1.0f, &gy, 0)) {
                /* on the track's ground: the wheel's own extent down along its axle (its model's x) */
                float l = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]), ay = l > 1e-6f ? fabsf(o[1]) / l : 0.0f;
                float ext = rad * sqrtf(sim_fmaxf(0.0f, 1.0f - ay * ay)) + hw * ay;
                o[13] += (gy + ext + ground[k][0] - o[13]) * ground[k][1];
                if (slot == 0 && ground[k][1] >= 1.0f && !(rest_said & (1u << (c * 2 + k)))) {
                    static const char *const k_wn[4] = {"LF", "RF", "LR", "RR"};
                    char line[200];
                    rest_said |= 1u << (c * 2 + k);
                    snprintf(line, sizeof(line), "pitcrew: crew 0: a %s wheel put down at %.2f s, its centre %.3f m over the track (radius %.3f, "
                             "half width %.3f, its axle %.0f deg from the vertical)", k_wn[c], g_clock, o[13] - gy, rad, hw,
                             sim_acosf(ay > 1.0f ? 1.0f : ay) * 57.2958f);
                    glview_log(line);
                }
            }
            o[12] -= o[0] * g[0] + o[4] * g[1] + o[8] * g[2];
            o[13] -= o[1] * g[0] + o[5] * g[1] + o[9] * g[2];
            o[14] -= o[2] * g[0] + o[6] * g[1] + o[10] * g[2];
        }
        wh->carry_n[c] = n;
    }
}

/* ~AI Pit Crews (port.h): each AI car's own animated crew at its own stall (crew.h slot CREW_SLOT_AI(i)), called when the
   car enters the lane for its stall (ai.c crew_track: the call on the simulation's clock, the same the minimum stop
   reads), fed until its men are back in the garage after the car has left (crew_idle); the set of the car's own kind
   (~Pit Crew Car Kind on its model), its stall's garage side, its own wheels, box, filler and driver's eye (its cockpit
   file's Eyepoint, read once); posed only within the game's crew's LOD distance of the frame's camera (CrewView.near);
   its wheels in the men's hands drawn with the car, or alone when the frame does not draw the car (carry_only). The
   game makes no crew for an AI car (spec_stands 8.2): the views draw them as the player's car's crew (capture_crew): at
   the wheel, at the monitor, in an instant replay as they stood when it began, never in a file played back. With crew.ini
   Livery=, each wears its own car's livery maps of the pit crew's slots (lv: spin_slot_tex, looked for once per car).
   served, car: the car's frame latched at its service's start (its point R on the stall's mark, where begin_stop puts
   it). ending: its stop over by a new session (ai_crews_reset) while its men may still be out: they walk back to the
   garage (CrewView.ended), fed until crew_idle. */
typedef struct AiCrewSlot {
    int on, served, ending;
    float call, car[12];
    float front[CREW_FRONT_N]; /* its stall's garage front (crew_front_fill), measured at its call */
    char veh[192];
    float eye[3];
    unsigned lv[CREW_LIVERY_SLOTS];
    int lv_ok;
} AiCrewSlot;
static AiCrewSlot *g_aic;
static int g_aic_n;

/* A sphere in a view's cone (its eye, its target, its vertical field in degrees, its width over its height): the
   diagonal's half angle and the sphere's own. */
static int cone_sees(const float eye[3], const float target[3], float vfov, float aspect, const float c[3], float r) {
    float d[3], f[3], dl, fl, ca, half;
    int k;
    for (k = 0; k < 3; k++) {
        d[k] = c[k] - eye[k];
        f[k] = target[k] - eye[k];
    }
    dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (dl <= r || fl < 1e-6f) return 1;
    ca = (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / (dl * fl);
    half = sim_atanf(sim_tanf(vfov * 0.5f * 3.14159265f / 180.0f) * sqrtf(1.0f + aspect * aspect)) + sim_asinf(r / dl);
    return half >= 3.14159265f || ca >= sim_cosf(half);
}

/* ~AI Pit Crews: an AI car's crew posed only when a view of the frame may draw it (port's cost choice: the game's crew is
   drawn within its STARTBOX.GMT's LODOut, 10 km on the installed tracks, so that its distance alone posed every crew):
   its stall, 10 m around (its men, their walk, its wheels), in the game's crew's LOD distance and in the cone of the main
   view or of the rear view; the men out of both are neither posed nor drawn, their stop's clock goes on. */
static int crew_seen(const float c[3]) {
    float aspect = g_dp.h > 1.0f ? g_dp.w / g_dp.h : 1.333f;
    if (!track_crew_near(c, g_dp.eye, 10.0f)) return 0;
    if (cone_sees(g_dp.eye, g_dp.target, track_lens_fov(g_dp.lens[0]), aspect, c, 10.0f)) return 1;
    return g_dp.mirror && cone_sees(g_dp.mirror_eye, g_dp.mirror_target, sim_fmaxf(g_dp.mirror_lens[0], g_dp.mirror_lens[1]), 1.0f, c, 10.0f);
}

/* Every AI car's stop over. walk: a new session (the cars placed again): its men still out walk back to the garage
   (capture_ai_crews: CrewView.ended; until 26 November 2026 they vanished there); 0: a new race load, its crew gone at
   once (the track's crews go with it). */
static void ai_crews_reset(int walk) {
    CrewView off;
    int i;
    memset(&off, 0, sizeof(off));
    off.now = g_clock;
    for (i = 0; i < g_aic_n; i++) {
        if (g_aic[i].on && walk) {
            g_aic[i].ending = 1;
        } else {
            if (g_aic[i].on) crew_set(CREW_SLOT_AI(i), &off);
            g_aic[i].on = g_aic[i].ending = 0;
        }
        /* the lent maps go with the race load (spin_pitbox_release) */
        g_aic[i].lv_ok = 0;
    }
}

/* An AI car's wheels in its crew's men's hands, with the car drawn this frame or alone (carry_only). */
static void ai_crew_wheels(int i, int slot, int drawn, const float pos[3], const float rot[9]) {
    SpinWheels *wh = 0;
    int j;
    for (j = 0; j < g_dp.ncars && !wh; j++) {
        if (g_dp.car[j].ai == i && !g_dp.car[j].wheels.carry_only) wh = &g_dp.car[j].wheels;
    }
    if (wh) {
        crew_wheels(slot, ai_body(i), wh, drawn);
    } else if (drawn) {
        SpinWheels tmp;
        memset(&tmp, 0, sizeof(tmp));
        crew_wheels(slot, ai_body(i), &tmp, 1);
        if (tmp.carry_n[0] || tmp.carry_n[1] || tmp.carry_n[2] || tmp.carry_n[3]) {
            DrawCar *d;
            if (g_dp.ncars >= g_dp.car_room) {
                g_dp.car_room = g_dp.ncars + 8;
                g_dp.car = xrealloc(g_dp.car, sizeof(DrawCar) * (size_t)g_dp.car_room);
            }
            d = &g_dp.car[g_dp.ncars++];
            memset(d, 0, sizeof(*d));
            memcpy(d->pos, pos, 3 * sizeof(float));
            memcpy(d->rot, rot, 9 * sizeof(float));
            d->wheels = tmp;
            d->wheels.carry_only = 1;
            ai_livery(i, d->dir, sizeof(d->dir), d->paint, sizeof(d->paint));
            d->ai = i;
            d->body = ai_body(i);
        }
    }
}

static void capture_ai_crews(void) {
    static VehCams vc; /* the cockpit file's eye of a car: read once per car and vehicle (static: large) */
    /* drawn as the player's crew is (capture_crew): in every view, never in a file played back */
    int i, n = ai_count(), on = port_on(PORT_AI_PIT_CREWS) && crew_active(), drawn = !(g_rp_replay_mode && !g_rp_instant);
    if (n > g_aic_n) {
        g_aic = xrealloc(g_aic, (size_t)n * sizeof(AiCrewSlot));
        memset(g_aic + g_aic_n, 0, (size_t)(n - g_aic_n) * sizeof(AiCrewSlot));
        g_aic_n = n;
    }
    for (i = 0; i < g_aic_n; i++) {
        AiCrewSlot *c = &g_aic[i];
        AiCrewStop s;
        CrewView v, off;
        float pos[3], rot[9], ref[3];
        int slot = CREW_SLOT_AI(i), k, w, started;
        memset(&off, 0, sizeof(off));
        off.now = g_clock;
        if (i >= n || !on || !ai_crew_stop(i, &s)) {
            /* the car no longer in the field: its crew gone at once (no place to walk back from) */
            if (c->on) crew_set(slot, &off);
            c->on = c->ending = 0;
            continue;
        }
        if (g_rp_instant) {
            /* An instant replay (the field paused): each crew as it stood when the replay began, its stall seen or not
               by the replay's camera; nothing of its stop is read again (the replayed car's place is not its car's). */
            if (c->on) {
                crew_hold(slot, crew_seen(s.stall));
                car_ai_pose(i, pos, rot);
                ai_crew_wheels(i, slot, drawn, pos, rot);
            }
            continue;
        }
        if (s.call >= 0 && c->on && s.call != c->call) {
            /* a new stop while the last one's men are still out: the crew called again */
            crew_set(slot, &off);
            c->on = c->ending = 0;
        }
        if (s.call >= 0 && !c->on) {
            c->on = 1;
            c->call = s.call;
            c->served = 0;
            crew_front_fill(c->front, s.stall, s.stall_yaw, garage_left_of(s.stall, s.stall_yaw, s.home));
        }
        if (!c->on) continue;
        if ((s.call < 0 || c->ending) && crew_idle(slot)) {
            crew_set(slot, &off);
            c->on = c->ending = 0;
            continue;
        }
        if (strcmp(c->veh, s.veh_file) != 0) {
            str_copy(c->veh, sizeof(c->veh), s.veh_file);
            load_vehicle_cams(&vc, s.veh_file, 1);
            memcpy(c->eye, vc.eyepoint, sizeof(c->eye));
            /* without an Eyepoint line, the cockpit's own default (cockpit.c) */
            if (c->eye[0] == 0 && c->eye[1] == 0 && c->eye[2] == 0) c->eye[1] = 0.8f;
            c->lv_ok = 0;
        }
        if (!c->lv_ok) {
            /* crew.ini Livery=: its car's maps of the pit crew's slots the sets' materials wear */
            unsigned lent = crew_livery_slots();
            c->lv_ok = 1;
            memset(c->lv, 0, sizeof(c->lv));
            if (lent) {
                char dir[PATH_CAP], paint[96];
                ai_livery(i, dir, sizeof(dir), paint, sizeof(paint));
                for (k = 0; k < CREW_LIVERY_SLOTS; k++) {
                    if ((lent >> k) & 1) c->lv[k] = spin_slot_tex(dir, paint, ai_slot(i), CREW_LIVERY_FIRST + k);
                }
            }
        }
        car_ai_pose(i, pos, rot);
        started = s.t0 >= c->call && (s.stop || s.until > s.t0);
        memset(&v, 0, sizeof(v));
        v.shown = 1;
        v.drawn = drawn;
        v.now = g_clock;
        memcpy(v.livery, c->lv, sizeof(v.livery));
        v.call = c->call;
        v.app = s.app;
        v.state = s.heading ? 2 : s.stop ? 3 : 4;
        v.stall[0] = sim_cosf(s.stall_yaw);
        v.stall[2] = -sim_sinf(s.stall_yaw);
        v.stall[4] = 1.0f;
        v.stall[6] = sim_sinf(s.stall_yaw);
        v.stall[8] = sim_cosf(s.stall_yaw);
        memcpy(v.stall + 9, s.stall, sizeof(s.stall));
        if (started && !c->served) {
            c->served = 1;
            memcpy(c->car, rot, sizeof(rot));
            memcpy(c->car + 9, s.stall, sizeof(s.stall));
        }
        memcpy(v.car, started ? c->car : v.stall, sizeof(v.car));
        memcpy(v.wheel, s.wheel, sizeof(v.wheel));
        v.garage_left = garage_left_of(s.stall, s.stall_yaw, s.home);
        memcpy(v.front, c->front, sizeof(v.front));
        v.front_ok = 1;
        /* its point R where it is drawn (its front on the CG axis: the wheel centres' frame) */
        for (k = 0; k < 3; k++) ref[k] = pos[k] + rot[6 + k] * s.front_z;
        {
            float dx = ref[0] - s.stall[0], dy = ref[1] - s.stall[1], dz = ref[2] - s.stall[2], gx = ref[0] - s.home[0], gz = ref[2] - s.home[2];
            v.approach = s.heading ? sqrtf(dx * dx + dy * dy + dz * dz) : -1.0f;
            v.away = sqrtf(dx * dx + dy * dy + dz * dz);
            v.garage_dist = sqrtf(gx * gx + gz * gz);
        }
        v.kind = -1;
        /* the car's own model (its wheels, box and kind), also while it is shown with the temporary vehicle (Delay Vehicle
           Graphics: a remote car's drawing only) */
        crew_view_car(&v, ai_own_body(i), pos, rot, c->eye, i);
        v.plan_mask = s.plan;
        v.plan_ok = 1;
        v.stopgo = s.stopgo;
        v.started = started;
        v.near = crew_seen(s.stall);
        if (started) {
            v.t0 = s.t0;
            v.release = s.until;
            v.fuel0 = s.flow_t0;
            v.fuel1 = s.flow_end;
            for (w = 0; w < 4; w++) {
                v.up[w] = s.down[w] > s.up[w] ? s.up[w] : 0.0f;
                v.down[w] = s.down[w] > s.up[w] ? s.down[w] : 0.0f;
            }
        }
        /* its stop over by a new session: the men walk back (crew.c keeps the stop's own view, this one's clock,
           drawing and car's place) */
        if (c->ending) v.ended = CREW_ENDED_SESSION;
        crew_set(slot, &v);
        ai_crew_wheels(i, slot, drawn, pos, rot);
    }
}

/* Port tool (journal): each car's kind for the animated crew, once a race load (the player's car, then every AI car of
   the field as it comes): its model's (~Pit Crew Car Kind), its HDV's Rules (~Pit Crew Stock Cars), the kind and the set
   it takes. */
static void crew_kinds_journal(void) {
    static int sc_said;
    int i, n = ai_count();
    if (!crew_active()) return;
    if (!g_crew_kinds_said) sc_said = 0;
    for (i = g_crew_kinds_said - 1; i < n || (!sc_said && i == n && ai_sc_body() >= 0 && ai_vehicle_file(-2)[0]); i++) {
        /* i == n: the safety car once it is set up (it never stops: its kind is only said) */
        int who = i == n ? -2 : i;
        char line[PATH_CAP + 400], name[24];
        const char *veh = who == -1 ? g_veh_path : ai_vehicle_file(who);
        int model = who == -1 ? spin_car_kind() : spin_body_car_kind(who == -2 ? ai_sc_body() : ai_body(who)), rules = ai_vehicle_rules(who);
        int kind = !port_on(PORT_PIT_CREW_CAR_KIND) ? -1 : crew_stock_of(model, who);
        if (who == -2) sc_said = 1;
        if (strrchr(veh, '/')) veh = strrchr(veh, '/') + 1;
        if (who >= 0) snprintf(name, sizeof(name), "ai%d", who);
        else str_copy(name, sizeof(name), who == -1 ? "player" : "safety car");
        if (port_value(PORT_PIT_CREW_TEAM_COLOURS) > 0 && (who == -1 || (who >= 0 && port_on(PORT_AI_PIT_CREWS)))) {
            /* ~Pit Crew Team Colours: the car's colours from its livery's body map (the generic slot wccarbody), once a
               race load, as the car comes (crew.h crew_team_livery) */
            uint8_t *data = 0;
            size_t size = 0;
            char file[112] = "";
            if (who == -1) {
                spin_player_slot_bytes(0, &data, &size, file, sizeof(file));
            } else {
                char dir[PATH_CAP], paint[96];
                ai_livery(who, dir, sizeof(dir), paint, sizeof(paint));
                spin_slot_bytes(dir, paint, ai_slot(who), 0, &data, &size, file, sizeof(file));
            }
            crew_team_livery(who == -1 ? 0 : CREW_SLOT_AI(who), kind, file, data, size);
            free(data);
        }
        snprintf(line, sizeof(line), "pitcrew: car kind: %s %s: its model %s, its HDV's Rules=%d%s: %s, set %s", name, veh,
                 model == 1 ? "open wheels" : model == 0 ? "closed wheels" : "not measured", rules, rules == 1 ? " (the game's stock car rules)" : "",
                 kind == 2 ? "a stock car" : kind == 1 ? "an open-wheeler" : kind == 0 ? "a closed car" : "of unknown kind (~Pit Crew Car Kind off or no model)",
                 crew_set_name(kind));
        glview_log(line);
    }
    if (n + 1 > g_crew_kinds_said) g_crew_kinds_said = n + 1;
}

/* The crew and the lane worker at their poses for the drawing, and the box outline (spec_stands 8.3, 8.4, 8.7).
   They are instances of the scene, shown or hidden by the pit object alone, and every view draws them as they are
   (spec_stands 15): at the wheel and at the monitor (its picture draws the scene's MAINVIEW, sub_4C8510); in an instant
   replay as they stood when it began (nothing runs the pit object of a replayed car, and the replay applies the crew's
   event to a remote car only: sub_5A7520, sub_491C60); never in a file played back (the crew made hidden, nothing shows
   it). Until 23 November 2026 the port drew them only at the wheel and outside a replay. */
static void capture_crew(void) {
    float pos[3], yaw, rot[9] = {0, 0, 0, 0, 1, 0, 0, 0, 0};
    int st = stop_state(), shown, game, k, color = (int)settings_value("Box Outline", 16711680.0f), which = -1;
    int file = g_rp_replay_mode && !g_rp_instant;
    /* The crew (crew_step): on the stall's turn, its origin at R (0, 0.4, 2.1) from the stall (sub_55C170); from the
       service's start on the car's turn, at the same offset from the car's point R (sub_562CA0). */
    game = g_crew.shown && track_pit(stall_pit(), pos, &yaw);
    shown = game && !file;
    if (shown) {
        if (g_crew.served) {
            memcpy(rot, g_crew.car, sizeof(rot));
            memcpy(pos, g_crew.car + 9, sizeof(pos));
        } else {
            rot[0] = sim_cosf(yaw);
            rot[2] = -sim_sinf(yaw);
            rot[6] = sim_sinf(yaw);
            rot[8] = sim_cosf(yaw);
        }
        for (k = 0; k < 3; k++) pos[k] += 0.4f * rot[3 + k] + 2.1f * rot[6 + k];
    }
    /* With the port's animated crew (crew.h) its men are drawn in place of the game's instance, by the same rule. */
    track_actor_pose(TRACK_ACTOR_CREW, shown && !crew_active(), pos, rot);
    if (crew_active()) {
        CrewView v;
        if (g_rp_instant) {
            /* An instant replay: the crew as it stood when the replay began (its last view, the session's clock still);
               the replayed car's place is not the crew's to read. */
            crew_hold(0, 1);
        } else {
            /* The animated crew's call follows the game's crew (game) from its own call (called, crew_show), its
               drawing the views' rule (shown). Its stop over (the game's crew hidden, a new session) while its men are
               still out (crew_idle): they walk back to the garage (crew.h CrewView.ended), drawn in every view but a
               file played back; until 26 November 2026 they vanished there. */
            int called = game && g_crew.called, ended = !called && !crew_idle(0) ? (g_crew.ended ? g_crew.ended : CREW_ENDED_HIDDEN) : 0;
            crew_view_fill(&v, st, called || ended, ended ? !file : shown, g_crew.served, g_crew.car);
            v.ended = v.shown ? ended : 0;
            crew_set(0, &v);
        }
    }
    /* The player's car's wheels in the crew's hands. */
    crew_wheels(0, 0, &g_dp.player_wheels, shown);
    /* The AI cars' own crews (~AI Pit Crews). */
    capture_ai_crews();
    crew_kinds_journal();
    /* The lane worker of his side, the other hidden: shown by the getting in alone (spec_stands 14.3), every placement
       (the return to the monitor's among them) hides him. */
    if (g_worker.state && !file) which = g_worker.side;
    track_actor_pose(TRACK_ACTOR_LEFT, which == 0, g_worker.pos, g_worker.rot);
    track_actor_pose(TRACK_ACTOR_RIGHT, which == 1, g_worker.pos, g_worker.rot);
    /* The box outline (sub_4BAE20, sub_4BA220): Box Outline >= 0, the player driving; the stall in the states 1 and 2;
       the grid slot in a race in the reconnaissance (phase 1), or in the formation lap of a formation and standing start
       30 s after it began (phase 3), while the car is not lined up on it (sub_469F00). */
    g_dp.outline_on = 0;
    if (color < 0 || !g_driving || pl_ai() || rp_on()) return;
    if (st == 1 || st == 2) {
        if (!track_pit(stall_pit(), pos, &yaw)) return;
    } else {
        int ph = game_phase(), lined;
        SlotOffset o;
        if (!race_session_is_race() || !(ph == 1 || (ph == 3 && g_start_mode == START_FORMATION && g_clock >= g_formation_t0 + 30.0f))) return;
        if (!track_grid(g_weekend.grid_slot, pos, &yaw)) return;
        /* Lined up (sub_469F00(0, 0)): in the lane; or under 1 m/s within 2 m of the slot, at most 1.375 m past it, the
           heading within acos 0.85. */
        slot_offset(pos, yaw, &o);
        lined = g_in_pits || (phys_speed() <= 1.0f && o.dist3 <= 2.0f && o.along <= 1.375f && o.dot >= 0.85f);
        if (lined) return;
    }
    {
        /* The car's feelers box (+2836..+2856): half its width + 0.25 m across, its length + 0.25 m behind the slot's
           mark, 0.025 m up. */
        float len = 0, wid = 0, x[3] = {sim_cosf(yaw), 0, -sim_sinf(yaw)}, z[3] = {sim_sinf(yaw), 0, sim_cosf(yaw)}, hw, l;
        float c[4][3];
        int j;
        phys_body_span(&len, &wid);
        hw = wid * 0.5f + 0.25f;
        l = len + 0.25f;
        pos[1] += 0.025f;
        for (k = 0; k < 3; k++) {
            c[0][k] = pos[k] + x[k] * hw;
            c[1][k] = pos[k] - x[k] * hw;
            c[2][k] = c[1][k] + z[k] * l;
            c[3][k] = c[0][k] + z[k] * l;
        }
        for (j = 0; j < 4; j++) {
            memcpy(g_dp.outline[2 * j], c[j], sizeof(c[j]));
            memcpy(g_dp.outline[2 * j + 1], c[(j + 1) & 3], sizeof(c[j]));
        }
        g_dp.outline_rgb[0] = (float)((color >> 16) & 255) / 255.0f;
        g_dp.outline_rgb[1] = (float)((color >> 8) & 255) / 255.0f;
        g_dp.outline_rgb[2] = (float)(color & 255) / 255.0f;
        g_dp.outline_on = 1;
    }
}

/* The outline's four segments as the game's line list (sub_5D7710) in the main view: each a quad one pixel wide at its
   depth, facing the eye (the drawing interface has no lines), in the colour, depth tested, not written, no light, no
   map, the view's fog as it is. h: the view's height in pixels. */
static void outline_draw(const float eye[3], float h) {
    float fov = track_lens_fov(g_dp.lens[0]), px = 2.0f * sim_tanf(fov * 0.5f * 3.14159265f / 180.0f) / (h > 1 ? h : 1);
    float xyz[4 * 4 * 3], uv[4 * 4 * 2];
    uint16_t idx[4 * 6];
    int s, k, v = 0, n = 0;
    if (!g_dp.outline_on || !eye) return;
    for (s = 0; s < 4; s++) {
        const float *a = g_dp.outline[2 * s], *b = g_dp.outline[2 * s + 1];
        float seg[3], mid[3], side[3], sl, e;
        int j;
        for (k = 0; k < 3; k++) {
            seg[k] = b[k] - a[k];
            mid[k] = 0.5f * (a[k] + b[k]) - eye[k];
        }
        side[0] = seg[1] * mid[2] - seg[2] * mid[1];
        side[1] = seg[2] * mid[0] - seg[0] * mid[2];
        side[2] = seg[0] * mid[1] - seg[1] * mid[0];
        sl = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        if (sl < 1e-6f) continue;
        for (j = 0; j < 2; j++) {
            const float *p = j ? b : a;
            float dist = sqrtf((p[0] - eye[0]) * (p[0] - eye[0]) + (p[1] - eye[1]) * (p[1] - eye[1]) + (p[2] - eye[2]) * (p[2] - eye[2]));
            e = 0.5f * px * dist / sl;
            for (k = 0; k < 3; k++) {
                xyz[(v + 2 * j) * 3 + k] = p[k] + side[k] * e;
                xyz[(v + 2 * j + 1) * 3 + k] = p[k] - side[k] * e;
            }
        }
        idx[n++] = (uint16_t)v;
        idx[n++] = (uint16_t)(v + 1);
        idx[n++] = (uint16_t)(v + 2);
        idx[n++] = (uint16_t)(v + 1);
        idx[n++] = (uint16_t)(v + 3);
        idx[n++] = (uint16_t)(v + 2);
        v += 4;
    }
    if (!n) return;
    memset(uv, 0, sizeof(uv));
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    gfx_basic_modelview(track_view_mv());
    gfx_basic_texture(0);
    gfx_basic_lighting(0);
    gfx_basic_alpha_test(0, 0);
    gfx_blend(0);
    gfx_cull(0);
    gfx_depth_test(1);
    gfx_depth_write(0);
    gfx_basic_color(g_dp.outline_rgb[0], g_dp.outline_rgb[1], g_dp.outline_rgb[2], 1.0f);
    gfx_basic_arrays_on(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_client(xyz, uv);
    gfx_draw_indexed_client(idx, n);
    gfx_basic_arrays_off(GFX_ARR_POS | GFX_ARR_UV);
    gfx_basic_color(1, 1, 1, 1);
    gfx_basic_texture(1);
    gfx_depth_write(1);
}

/* ~Rain Splashes: a car of the frame for the spray behind it (splash.h), with ~Spray Drops its model's tyres and box. */
static void spray_car(int id, int body, const float pos[3], const float rot[9]) {
    SplashCar c;
    int k;
    if (!port_on(PORT_RAIN_SPLASHES)) return;
    memset(&c, 0, sizeof(c));
    c.id = id;
    memcpy(c.pos, pos, sizeof(c.pos));
    memcpy(c.rot, rot, sizeof(c.rot));
    if (port_value(PORT_SPRAY_DROPS) > 0.0f) {
        for (k = 0; k < 4; k++) {
            float hw = 0.0f, nut = 0.0f;
            if (!spin_body_wheel_geom(body, k, c.wheel[k], &c.wheel[k][3]) || !(c.wheel[k][3] > 0.05f)) break;
            c.width[k] = spin_body_wheel_shape(body, k, &hw, &nut) && hw > 0.02f ? 2.0f * hw : 0.0f;
        }
        c.wheels = k == 4;
        if (!spin_body_car_box(body, c.lo, c.hi)) memset(c.hi, 0, sizeof(c.hi));
    }
    sky_spray_car(&c);
}

/* The beams of the frame (lights.c): every car on the track with its headlights shown, drawn or not. The rear view
   draws them with the driving and onboard cameras only (sub_439840). */
static void capture_beams(void) {
    LightsProjector p;
    int i, n = ai_count();
    lights_frame_begin(!g_spectator && (g_camera == CAM_COCKPIT || g_camera == CAM_NOSE || g_camera == CAM_TV_COCKPIT ||
                                        g_camera == CAM_ONBOARD));
    for (i = 0; i < n; i++) {
        float pos[3], rot[9];
        if (!ai_present(i)) continue;
        car_ai_pose(i, pos, rot);
        /* the port's spray behind the cars (~Rain Splashes) */
        spray_car(1 + i, ai_body(i), pos, rot);
        if (!spin_body_projector(ai_body(i), &p)) continue;
        lights_car(1 + i, &p, pos, rot, car_ai_head(i), g_follow_ai == i);
    }
    spray_car(0, 0, g_dp.player_pos, g_dp.player_rot);
    if (g_dp.sc_on && spin_body_projector(g_dp.sc_body, &p)) lights_car(-2, &p, g_dp.sc_pos, g_dp.sc_rot, wfx_sc_headlights(), 0);
    if (spin_body_projector(0, &p)) lights_car(0, &p, g_dp.player_pos, g_dp.player_rot, g_dp.player_state.headlights, g_follow_ai < 0);
}

/* The state the drawing reads of the track, its objects and the effects, as the steps left it (simthread.h). */
static void publish(void) {
    int bad = objects_take_unfinite();
    track_publish();
    /* The port's rain, splashes and spray on the replayed moment's time while a replay plays (sky.h sky_scene_time). */
    sky_scene_time(rp_on(), replay_time());
    objects_publish();
    particles_publish();
    if (bad) {
        /* The objects' safety (objects.c obj_advance): it should never act; when it does, the log says so. */
        char line[120];
        snprintf(line, sizeof(line), "objects: %d free object(s) whose state was not a number, taken away", bad);
        ai_note(line);
    }
}

/* ---------- The number pylon (pylon.h; spec_circuits 11.1; sub_4B7670 from OnScreen's frame) ----------
   Once a frame in a session: every second of real time, the car numbers of the first places on the scene's pylon. A
   car's number is its VEH's (the slot's copy, 7 characters), read once per session: index 0 the player, 1 + i AI i. */
static char (*g_pyl_num)[8];
static int g_pyl_num_n;
static unsigned g_pyl_frame;

static void pylon_numbers_forget(void) {
    free(g_pyl_num);
    g_pyl_num = 0;
    g_pyl_num_n = 0;
}

static const char *pylon_car_number(int ai) {
    int k = ai + 1;
    if (k < 0) return "";
    if (k >= g_pyl_num_n) {
        int n = race_field_n() + 1, j;
        char(*grown)[8];
        if (n <= k) n = k + 1;
        grown = realloc(g_pyl_num, (size_t)n * sizeof(*grown));
        if (!grown) return "";
        for (j = g_pyl_num_n; j < n; j++) grown[j][0] = 1; /* 1: not read yet */
        g_pyl_num = grown;
        g_pyl_num_n = n;
    }
    if (g_pyl_num[k][0] == 1) {
        AiDash d;
        g_pyl_num[k][0] = 0;
        if (ai < 0) pylon_number_of(g_veh_path, g_pyl_num[k], sizeof(g_pyl_num[k]));
        else if (ai_dash(ai, &d)) pylon_number_of(d.veh_file, g_pyl_num[k], sizeof(g_pyl_num[k]));
    }
    return g_pyl_num[k];
}

/* ---------- The automatic director (camera.h; spec_cameras 7.2; sub_43C210 in the camera manager's frame) ----------
   While armed, at its time: the group picked pressed (twice when it is not the current mode), one time in three the car
   ahead watched; the camera commands are not read meanwhile. Its time runs on the session's clock (a replay's |step|). */
static float g_dir_clock = -1.0f;
static unsigned g_dir_frame;
static int g_dir_test; /* test word "director": armed from the session's start, 1 to 15 s (the [AUTOLAUNCH] QuickRace's) */

static int director_mode(void) {
    int cam = view_cam();
    if (g_spectator || cam == CAM_TRACKSIDE) return 1;
    return cam == CAM_NOSE ? CAMMODE_DRIVING : cam == CAM_COCKPIT ? CAMMODE_COCKPIT : cam == CAM_TV_COCKPIT ? CAMMODE_TV
           : cam == CAM_ONBOARD ? CAMMODE_ONBOARD : CAMMODE_SWINGMAN;
}

static void director_press(int mode) {
    race_camera_press(mode == CAMMODE_DRIVING ? RACE_CAMS_DRIVING : mode == CAMMODE_SWINGMAN ? RACE_CAMS_SWINGMAN
                      : mode == CAMMODE_ONBOARD ? RACE_CAMS_ONBOARD : RACE_CAMS_TRACKING);
}

static void view_vehicle(int dir, int *watch);

static void director_frame(void) {
    float dt;
    int mode, twice, next;
    if (g_dir_test && !camera_director_armed() && g_session_count) camera_director_arm(1, 15);
    if (!camera_director_armed()) {
        g_dir_clock = -1.0f;
        return;
    }
    dt = g_dir_clock < 0.0f ? 0.0f : g_clock - g_dir_clock;
    g_dir_clock = g_clock;
    if (!camera_director_tick(dt < 0.0f ? -dt : dt, director_mode(), &mode, &twice, &next)) return;
    director_press(mode);
    if (twice) director_press(mode);
    if (next) {
        if (g_driving) {
            view_vehicle(-1, &g_drive_watch);
        } else {
            /* The monitor: the car one place ahead of the watched one (View Next Vehicle). */
            int cap = race_field_n(), n, i;
            RaceStanding *st = malloc((size_t)(cap > 0 ? cap : 1) * sizeof(RaceStanding));
            if (st) {
                n = race_standings(st, cap);
                for (i = 0; i < n; i++) {
                    if (st[i].ai == (g_watch >= 0 ? g_watch : -1)) {
                        g_watch = st[(i - 1 + n) % n].ai;
                        break;
                    }
                }
                free(st);
            }
        }
    }
}

void race_test_director(int on) {
    g_dir_test = on;
    if (!on) camera_director_disarm();
}

static void pylon_frame(void) {
    unsigned frame = glview_frame_number();
    if (frame == g_pyl_frame && g_pyl_frame) return;
    g_pyl_frame = frame;
    if (pylon_due()) {
        int cap = race_field_n() + 1, n, i;
        RaceStanding *st = malloc((size_t)cap * sizeof(RaceStanding));
        const char **nums = malloc((size_t)cap * sizeof(const char *));
        if (st && nums) {
            n = race_standings(st, cap);
            for (i = 0; i < n; i++) nums[i] = pylon_car_number(st[i].ai);
            pylon_draw(nums, n);
        }
        free(st);
        free(nums);
    }
    track_set_scoreboard(pylon_texture());
}

/* The pieces knocked off the cars (their objects as objects_publish found them): each with its car's model and, for an
   AI car, its livery. A piece of a car no longer in the session is not drawn. */
static void capture_pieces(void) {
    int n = objects_drawn_count(), na = ai_count(), id, k;
    g_dp.npieces = 0;
    if (na > g_dp.lv_room) {
        g_dp.lv = xrealloc(g_dp.lv, sizeof(DrawLivery) * (size_t)na);
        g_dp.lv_room = na;
    }
    for (k = 0; k < na; k++) g_dp.lv[k].ok = 0;
    for (id = 0; id < n; id++) {
        DrawPiece *d;
        float pos[3], rot[9];
        int car, type, index, shadow, ai, body;
        if (!objects_drawn_piece(id, &car, &type, &index, &shadow, pos, rot)) continue;
        if (car == AI_GRID_PLAYER) {
            ai = -1;
            body = 0;
        } else if (car == AI_GRID_SC) {
            if (!g_dp.sc_on) continue;
            ai = -2;
            body = g_dp.sc_body;
        } else {
            ai = car - AI_GRID_FIELD;
            if (ai < 0 || ai >= na || !ai_present(ai)) continue;
            body = ai_body(ai);
            if (!g_dp.lv[ai].ok) {
                ai_livery(ai, g_dp.lv[ai].dir, sizeof(g_dp.lv[ai].dir), g_dp.lv[ai].paint, sizeof(g_dp.lv[ai].paint));
                g_dp.lv[ai].ok = 1;
            }
        }
        if (g_dp.npieces >= g_dp.piece_room) {
            g_dp.piece_room = g_dp.piece_room ? g_dp.piece_room * 2 : 32;
            g_dp.piece = xrealloc(g_dp.piece, sizeof(DrawPiece) * (size_t)g_dp.piece_room);
        }
        d = &g_dp.piece[g_dp.npieces++];
        memcpy(d->pos, pos, sizeof(d->pos));
        memcpy(d->rot, rot, sizeof(d->rot));
        d->ai = ai;
        d->body = body;
        if (ai >= 0) {
            ReplayView rv;
            d->gone = rp_view(ai, &rv) ? 0x3FFFFu & ~rv.parts : ai_parts_gone(ai);
        } else {
            d->gone = ai == -2 ? g_dp.sc_gone : g_dp.player_gone;
        }
        d->half = type != OBJ_WHEEL && index >= PHYS_CHUNK ? index / PHYS_CHUNK : 0;
        if (d->half) index %= PHYS_CHUNK;
        d->bit = type == OBJ_WHEEL ? index : type == OBJ_WING ? 4 + index : 6 + index;
        if (d->half) {
            /* A half the air tore off is drawn once its car's history has it torn off at or before the time drawn (a
               replay going back before its tear shows it on its car; its object would already stand at its first event
               after it), and then for good: a repair (at the pits, the car reloaded at the monitor) puts the piece back
               on the car while its old half lies on the track, as the game's pieces do (spec_circuits 10.6). Until 25
               November 2026 the half was drawn only while the car's history had it gone: a repair made it vanish. */
            unsigned c = hub_hist_cut_by(ai >= 0 ? 1 + ai : ai == -1 ? 0 : -2, rp_on() ? (float)replay_time() : g_clock);
            if (!((c >> (2 * (d->bit - 4)) & 3u) & (unsigned)d->half)) {
                g_dp.npieces--;
                continue;
            }
        }
        /* (A half casts no shadow of its own: the shadow is the whole piece's.) */
        d->shadow = d->half ? 0 : shadow;
    }
}

static void capture_cars(void) {
    int i, n = ai_count();
    g_dp.ncars = 0;
    if (n > g_dp.car_room) {
        g_dp.car = xrealloc(g_dp.car, sizeof(DrawCar) * (size_t)n);
        g_dp.car_room = n;
    }
    for (i = 0; i < n; i++) {
        DrawCar *c;
        if (!g_ai_vis[i]) continue;
        if (!ai_present(i) || ai_remote_hidden(i)) continue;
        c = &g_dp.car[g_dp.ncars++];
        memset(&c->wheels, 0, sizeof(c->wheels));
        car_ai_wheels(i, c->wheels.steer, c->wheels.roll, c->wheels.offset);
        hub_draw(1 + i, &c->wheels, 1);
        car_ai_spin(i, &c->wheels);
        car_ai_pose(i, c->pos, c->rot);
        ai_livery(i, c->dir, sizeof(c->dir), c->paint, sizeof(c->paint));
        c->ai = i;
        c->body = ai_body(i);
        /* Its pieces knocked off: the replay's present parts when it plays, else its physics'. */
        {
            ReplayView v;
            c->gone = rp_view(i, &v) ? 0x3FFFFu & ~v.parts : ai_parts_gone(i);
        }
        c->brake = car_ai_brake(i);
        /* Its discs, hot from its own braking (spec_objets_etat 7, the AI's physics); in a replay, the glows recorded. */
        ai_disc_temps(i, c->disc_t);
        c->glow_on = rp_on() && 1 + i <= RP_CARS && g_fx_rp_on[1 + i];
        if (c->glow_on) vfx_state_glow(g_fx_rp_state[1 + i], c->glow);
        /* Its headlights, rain light and reverse light (spec_phares 3, 5). */
        c->head = car_ai_head(i);
        /* The rain light forced in the pit lane for a car whose engine has SpeedLimiter (sub_5960C0, spec_phares 3.4). */
        c->rain = wfx_rain_light(1 + i, g_clock, ai_rain_forced(i));
        /* A car whose driver has left it is shown empty (spec_replacements 8.3). */
        c->driver_out = ai_driver_out(i);
        c->reverse = car_ai_reverse(i);
        /* The steering wheel follows the AI's own steering command (spec_vue 5.1). */
        c->steer = car_ai_steer_input(i);
        c->parked = car_ai_parked(i);
        /* The image of its BACKFIRE instance (spec_effets 7.2). */
        c->backfire = vfx_backfire_frame(1 + i, rp_on() ? replay_time() : g_clock, spin_body_backfire_frames(c->body));
    }
    {
        /* The mod's safety car, from its rFm; during a replay, as recorded at its slot (spec_replay 8.3). */
        float roll = 0, steer = 0, spin[4] = {0, 0, 0, 0};
        unsigned sc_rp_gone = 0;
        int k, spin_gate = 1, tread[4] = {0, 0, 0, 0};
        if (rp_on()) {
            ReplayView v;
            char path[PATH_CAP];
            g_dp.sc_on = replay_view(RP_SC_SLOT, &v) && (g_dp.sc_body = ai_sc_body()) >= 0 &&
                         apps_safety_car(path, sizeof(path), g_dp.sc_dir, sizeof(g_dp.sc_dir), g_dp.sc_paint, sizeof(g_dp.sc_paint));
            if (g_dp.sc_on) {
                memcpy(g_dp.sc_pos, v.pos, sizeof(g_dp.sc_pos));
                memcpy(g_dp.sc_rot, v.rot, sizeof(g_dp.sc_rot));
                roll = v.roll[0];
                memcpy(spin, v.wheel, sizeof(spin));
                spin_gate = 0;
                sc_rp_gone = 0x3FFFFu & ~v.parts;
            }
        } else {
            g_dp.sc_on = ai_safety_car(g_dp.sc_pos, g_dp.sc_rot, &roll, &steer, &g_dp.sc_body, g_dp.sc_dir, sizeof(g_dp.sc_dir),
                                       g_dp.sc_paint, sizeof(g_dp.sc_paint));
            /* Drawn where the game draws it: its last tick carried to the frame's clock. */
            if (g_dp.sc_on) ai_sc_pose_shown(g_dp.sc_pos, g_dp.sc_rot);
            /* It is an AI car (type 1) for its blurred images (spec_objets_etat 2.2). */
            if (g_dp.sc_on) ai_wheel_spin(-1, spin, tread);
        }
        if (g_dp.sc_on) {
            memset(&g_dp.sc_wheels, 0, sizeof(g_dp.sc_wheels));
            for (k = 0; k < 4; k++) g_dp.sc_wheels.roll[k] = roll;
            g_dp.sc_wheels.steer[0] = g_dp.sc_wheels.steer[1] = steer;
            memcpy(g_dp.sc_wheels.spin, spin, sizeof(spin));
            g_dp.sc_wheels.spin_set = 1;
            g_dp.sc_wheels.spin_gate = spin_gate;
            memcpy(g_dp.sc_wheels.tread, tread, sizeof(tread));
            hub_draw(-2, &g_dp.sc_wheels, 1);
            ai_disc_temps(-1, g_dp.sc_disc);
        }
        g_dp.sc_gone = g_dp.sc_on ? (rp_on() ? sc_rp_gone : ai_sc_parts_gone()) : 0;
        g_dp.sc_warn = 0;
        if (g_dp.sc_on) {
            AiYellowInfo yi;
            ai_yellow_info_peek(&yi);
            g_dp.sc_warn = yi.sc_on;
        }
    }
    {
        /* Our car. */
        SpinWheels *wheels = &g_dp.player_wheels;
        SpinCarState *state = &g_dp.player_state;
        PhysProbe probe;
        PhysFfb ffb;
        ReplayView rv;
        int replayed = rp_view(-1, &rv);
        float steer_in;
        phys_wheels(wheels->steer, wheels->roll, wheels->offset);
        /* On the full physics, its wheels' axles and carriers (camber, toe), as the game draws them (sub_588E20). */
        wheels->full = phys_wheel_axes(wheels->axle, wheels->up);
        /* Its blurred images (spec_objets_etat 2.2): its wheels' spins, ungated on the full physics (type 0); driven by
           the AI (type 1), within the 400 m gate. */
        phys_wheel_spin(wheels->spin);
        /* ~Tread Per Wheel (port.h): each wheel its own compound's image; the game's: the car's, on the four. */
        if (port_on(PORT_TREAD_PER_WHEEL)) phys_tread_wheels(wheels->tread);
        else for (i = 0; i < 4; i++) wheels->tread[i] = phys_tread_image();
        wheels->spin_set = 1;
        wheels->spin_gate = pl_ai();
        phys_probe(&probe);
        memset(state, 0, sizeof(*state));
        state->headlights = race_headlights_shown();
        state->brake = pl_brake();
        state->ai_driven = pl_ai();
        state->reverse = phys_gear_shown() < 0;
        /* Lit by the weather, or forced by the pit limiter available and switched on (spec_phares 5.4, 5.5). */
        state->rain_light = wfx_rain_light(0, g_clock, phys_has_speed_limiter() && g_limiter);
        /* The steering wheel shows the steering input itself, not the speed-reduced wheel angle (spec_vue 5.1.2). */
        if (pl_ai()) {
            steer_in = ai_player_steer_input();
        } else {
            phys_ffb(&ffb);
            steer_in = ffb.steer;
            if (steer_in > -0.0001f && steer_in < 0.0001f) steer_in = stepin_steer();
        }
        if (steer_in < -1.0f) steer_in = -1.0f;
        if (steer_in > 1.0f) steer_in = 1.0f;
        state->steer = steer_in;
        if (replayed) {
            /* Our car at the replay time. */
            rp_wheels(&rv, wheels->steer, wheels->roll, wheels->offset);
            wheels->full = 0;
            memcpy(wheels->spin, rv.wheel, sizeof(wheels->spin));
            wheels->spin_gate = 0;
            state->headlights = rv.headlights;
            state->brake = rv.brake;
            state->reverse = rv.gear < 0;
            state->steer = sim_fmaxf(-1.0f, sim_fminf(1.0f, rv.steer));
            /* Its discs' glow as recorded (spec_objets_etat 7). */
            state->glow_set = g_fx_rp_on[0];
            if (state->glow_set) vfx_state_glow(g_fx_rp_state[0], state->glow);
        }
        /* Its hubs (~Hub Damage): the full physics' wheels stand where its moved hubs hold them already. */
        hub_draw(0, wheels, !wheels->full);
        /* The game's Steering Wheel Range; the car's own rotation with ~Steering Per Car (steering.h) */
        state->wheel_range = steering_drawn_rotation();
        state->backfire = vfx_backfire_frame(0, rp_on() ? replay_time() : g_clock, spin_body_backfire_frames(0));
        memcpy(state->brake_temp, probe.brake_temp, sizeof(state->brake_temp));
        g_dp.player_watched = g_follow_ai < 0;
        g_dp.player_vis = g_player_vis && !g_no_player;
        g_dp.player_gone = replayed ? 0x3FFFFu & ~rv.parts : phys_parts_gone();
        player_shown(g_dp.player_pos, g_dp.player_rot);
    }
    capture_pieces();
    /* the port's rain on the cars (rainfx.h): the weather's quantities of the frame */
    rainfx_frame(sky_scene_clock());
    capture_beams();
    capture_crew();
}

/* The pieces knocked off the cars, each where its object is, with its car's model and livery (spec_circuits 4.9). */
static void draw_pieces_exec(void) {
    int k;
    for (k = 0; k < g_dp.npieces; k++) {
        const DrawPiece *d = &g_dp.piece[k];
        int ghost = d->ai != -1;
        if (g_x_eye) spin_set_camera(g_x_eye, g_x_target);
        if (d->ai >= 0) {
            spin_use_body(d->body);
            spin_set_ghost_slot(ai_slot(d->ai));
            spin_set_ghost_livery(g_dp.lv[d->ai].dir, g_dp.lv[d->ai].paint);
            spin_set_draw_id(1 + d->ai);
        } else if (d->ai == -2) {
            spin_use_body(d->body);
            spin_set_ghost_slot(-1);
            spin_set_ghost_livery(g_dp.sc_dir, g_dp.sc_paint);
            spin_set_draw_id(-2);
        }
        spin_set_parts_gone(d->gone);
        if (d->half) spin_draw_chunk(d->bit, d->half, d->pos, d->rot, ghost);
        else spin_draw_piece(d->bit, d->pos, d->rot, ghost);
        spin_set_parts_gone(0);
        if (ghost) {
            spin_set_ghost_livery(0, 0);
            spin_use_body(0);
        }
    }
    spin_set_draw_id(0);
}

/* The cars drawn in the view being drawn: all (0), or those within this distance of the main camera (the wet ground's
   own view, wet_view_cars). */
static float g_cars_near;

static int car_near_eye(const float pos[3]) {
    float dx = pos[0] - g_dp.eye[0], dy = pos[1] - g_dp.eye[1], dz = pos[2] - g_dp.eye[2];
    return g_cars_near <= 0.0f || dx * dx + dy * dy + dz * dz <= g_cars_near * g_cars_near;
}

/* The AI cars and the safety car; main_view: the main picture (the monitor's watched car), not the rear view. */
static void draw_ai_exec(int main_view) {
    float garage = settings_value("Garage Detail", 1.0f);
    int k;
    for (k = 0; k < g_dp.ncars; k++) {
        const DrawCar *c = &g_dp.car[k];
        int watched = main_view && c->ai == g_dp.mon_watch;
        if (!car_near_eye(c->pos)) continue;
        /* g7: the followed AI car in its camera's display mode, in either view (spec_retros_cockpit 3). */
        if (c->ai == g_dp.watch_ai) spin_set_display(g_dp.disp_mode, !main_view || g_dp.look_rear);
        spin_use_body(c->body);
        spin_set_ghost_slot(ai_slot(c->ai));
        spin_set_ghost_livery(c->dir, c->paint);
        spin_set_ghost_brake(c->brake);
        spin_set_ghost_discs(c->disc_t);
        spin_set_ghost_glow(c->glow_on ? c->glow : 0);
        spin_set_ghost_lights(c->head, c->rain);
        spin_set_ghost_reverse(c->reverse);
        spin_set_draw_id(1 + c->ai);
        spin_set_ghost_backfire(c->backfire);
        spin_set_ghost_steer(c->steer);
        spin_set_ghost_driver(!c->driver_out);
        if (watched && g_dp.mon_cockpit) spin_focus_cockpit(1);
        /* The car watched on the monitor: arms shown and, a port addition, its paint at full size. */
        spin_set_watched(watched);
        /* Garage Detail: the LOD distances of a car parked at its garage (spec_perf 3.5). */
        if (c->parked) spin_set_lod_scale(garage);
        spin_set_parts_gone(c->gone);
        draw_posed(c->pos, c->rot, &c->wheels, 1);
        spin_set_parts_gone(0);
        spin_set_display(-1, 0);
        spin_focus_cockpit(0);
        spin_set_watched(0);
        spin_set_ghost_livery(0, 0);
        spin_set_ghost_lights(0, 0);
        spin_set_ghost_reverse(0);
        spin_set_ghost_backfire(0);
        spin_set_ghost_driver(1);
        spin_set_ghost_discs(0);
        spin_set_ghost_glow(0);
        spin_use_body(0);
    }
    if (g_dp.sc_on && car_near_eye(g_dp.sc_pos)) {
        float pos[3];
        memcpy(pos, g_dp.sc_pos, sizeof(pos));
        spin_use_body(g_dp.sc_body);
        pos[1] += spin_ground_lift();
        spin_set_ghost_slot(-1);
        spin_set_ghost_livery(g_dp.sc_dir, g_dp.sc_paint);
        spin_set_ghost_brake(0);
        spin_set_ghost_discs(g_dp.sc_disc);
        spin_set_ghost_steer(0);
        /* Its headlights: the AI's rule (spec_phares 3). Its warning lights: its byte +0x17AF, "leading" (sub_5B2BA0,
           spec_circuits 11.3). */
        spin_set_ghost_lights(wfx_sc_headlights(), 0);
        spin_set_ghost_warning(g_dp.sc_warn);
        spin_set_draw_id(-2);
        spin_set_parts_gone(g_dp.sc_gone);
        draw_posed(pos, g_dp.sc_rot, &g_dp.sc_wheels, 1);
        spin_set_parts_gone(0);
        spin_set_ghost_warning(0);
        spin_set_ghost_lights(0, 0);
        spin_set_ghost_livery(0, 0);
        spin_set_ghost_discs(0);
        spin_use_body(0);
    }
    spin_set_draw_id(0);
    draw_pieces_exec();
}

/* Test word "carsolo" (race_test_car_solo): the cars alone; the scale on the watched car's LOD distances that keeps its
   near meshes from the camera's distance. */
static int g_test_car_solo;
static float g_car_solo_lod = 1.0f;

static void draw_car_exec(void *ctx) {
    (void)ctx;
    if (g_dp.ncars > 0) {
        const DrawCar *c = &g_dp.car[0];
        char _ll[192];
        snprintf(_ll, sizeof(_ll), "race: wheel spin view=%s car=%d spin0=%.4f spin1=%.4f spin2=%.4f spin3=%.4f gate=%d",
                 "main", c->ai, (double)c->wheels.spin[0], (double)c->wheels.spin[1], (double)c->wheels.spin[2], (double)c->wheels.spin[3], c->wheels.spin_gate);
        glview_log(_ll);
    }
    if (!g_test_car_solo) draw_ai_exec(1);
    spin_set_car_state(&g_dp.player_state);
    spin_set_watched(g_dp.player_watched);
    if (g_dp.player_watched) spin_set_display(g_dp.disp_mode, g_dp.look_rear);
    spin_set_parts_gone(g_dp.player_gone);
    if (g_test_car_solo) spin_set_lod_scale(g_car_solo_lod);
    if (g_dp.player_vis) draw_posed(g_dp.player_pos, g_dp.player_rot, &g_dp.player_wheels, 0);
    spin_set_parts_gone(0);
    spin_set_display(-1, 0);
    spin_set_watched(0);
    /* The box outline, in the main view only (sub_4BA220 draws in the main camera's view). */
    outline_draw(g_x_eye, g_dp.h);
}

/* The rear view's cars (spec_perf 1.7, spec_retros_cockpit 1.6): every car the frame selected, the watched one with
   the rear view's switches of its display mode (the Self In ... Rearview keys). */
static void draw_mirror_cars_exec(void *ctx) {
    (void)ctx;
    spin_set_draw_mirror(1);
    if (g_dp.ncars > 0) {
        const DrawCar *c = &g_dp.car[0];
        char _ll[192];
        snprintf(_ll, sizeof(_ll), "race: wheel spin view=%s car=%d spin0=%.4f spin1=%.4f spin2=%.4f spin3=%.4f gate=%d",
                 "mirror", c->ai, (double)c->wheels.spin[0], (double)c->wheels.spin[1], (double)c->wheels.spin[2], (double)c->wheels.spin[3], c->wheels.spin_gate);
        glview_log(_ll);
    }
    draw_ai_exec(0);
    spin_set_car_state(&g_dp.player_state);
    spin_set_watched(g_dp.player_watched);
    if (g_dp.player_watched) spin_set_display(g_dp.disp_mode, 1);
    spin_set_parts_gone(g_dp.player_gone);
    if (g_dp.player_vis) draw_posed(g_dp.player_pos, g_dp.player_rot, &g_dp.player_wheels, 0);
    spin_set_parts_gone(0);
    spin_set_display(-1, 0);
    spin_set_watched(0);
    spin_set_draw_mirror(0);
}

/* ---- shadows (spec_ombres; shadows.c) ---- */

/* shadow_car_draw's index of the knocked-off pieces (their place in g_dp.piece added). */
#define SHADOW_DEBRIS_INDEX 1000

/* One picture of the main view (main_views, below): its rectangle (x, y, w, h), its target and its up (have_up 0:
   level with the horizon); the eye is g_dp's. */
typedef struct MainView {
    float rect[4], target[3], up[3];
    int have_up;
} MainView;
static int main_views(MainView mv[3]);

/* A car's casters into its shadow map (the callback of shadows_update): the car selected and posed as the main view
   draws it. index: the place in g_dp.car, g_dp.ncars the safety car, -1 our car. */
static void shadow_car_draw(int index, void *ctx) {
    (void)ctx;
    if (index >= SHADOW_DEBRIS_INDEX) {
        int k = index - SHADOW_DEBRIS_INDEX;
        if (k < g_dp.npieces) spin_shadow_draw_piece(g_dp.piece[k].body, g_dp.piece[k].bit, g_dp.piece[k].pos, g_dp.piece[k].rot);
        return;
    }
    if (g_x_eye) spin_set_camera(g_x_eye, g_x_target);
    if (index < 0) {
        spin_set_car_state(&g_dp.player_state);
        spin_set_watched(g_dp.player_watched);
        spin_set_parts_gone(g_dp.player_gone);
        spin_set_draw_id(0);
        spin_shadow_draw_car(g_dp.player_pos, g_dp.player_rot, &g_dp.player_wheels, 0);
        spin_set_parts_gone(0);
        spin_set_watched(0);
    } else if (index >= g_dp.ncars) {
        float pos[3];
        memcpy(pos, g_dp.sc_pos, sizeof(pos));
        spin_use_body(g_dp.sc_body);
        pos[1] += spin_ground_lift();
        spin_set_parts_gone(g_dp.sc_gone);
        spin_set_draw_id(-2);
        spin_shadow_draw_car(pos, g_dp.sc_rot, &g_dp.sc_wheels, 1);
        spin_set_draw_id(0);
        spin_set_parts_gone(0);
        spin_use_body(0);
    } else {
        const DrawCar *c = &g_dp.car[index];
        int watched = c->ai == g_dp.mon_watch;
        spin_use_body(c->body);
        if (watched && g_dp.mon_cockpit) spin_focus_cockpit(1);
        spin_set_watched(watched);
        if (c->parked) spin_set_lod_scale(settings_value("Garage Detail", 1.0f));
        spin_set_parts_gone(c->gone);
        spin_set_draw_id(1 + c->ai);
        spin_shadow_draw_car(c->pos, c->rot, &c->wheels, 1);
        spin_set_draw_id(0);
        spin_set_parts_gone(0);
        spin_focus_cockpit(0);
        spin_set_watched(0);
        spin_use_body(0);
    }
}

/* The cars of the main view into the sun's cascades (track_sun_shadows, ~Dynamic Shadows): every car the view draws, as
   it draws them (the player's car in its cockpit mode in a cockpit view), their opaque parts only (spin.c's caster
   pass). */
static void sun_cars_exec(void *ctx) {
    (void)ctx;
    draw_ai_exec(1);
    spin_set_car_state(&g_dp.player_state);
    spin_set_watched(g_dp.player_watched);
    if (g_dp.player_watched) spin_set_display(g_dp.disp_mode, g_dp.look_rear);
    spin_set_parts_gone(g_dp.player_gone);
    if (g_dp.player_vis) draw_posed(g_dp.player_pos, g_dp.player_rot, &g_dp.player_wheels, 0);
    spin_set_parts_gone(0);
    spin_set_display(-1, 0);
    spin_set_watched(0);
}

/* A car of the frame given to shadows.c: the sphere of its body's shadow mesh at its pose. */
static void shadow_car_add(int index, int id, int body, const float pos[3], const float rot[9]) {
    ShadowSpec spec;
    float c[3], w[3], r;
    int k;
    if (!spin_body_shadow(body, &spec, c, &r)) return;
    for (k = 0; k < 3; k++) w[k] = pos[k] + rot[k] * c[0] + rot[3 + k] * c[1] + rot[6 + k] * c[2];
    shadows_car(index, id, &spec, w, r, rot);
}

/* The frame's shadow maps for the main view prepared in g_dp (shadows_update through track_shadow_maps), once: before
   the frame's picture is begun when the view is already prepared (race_offscreen_execute), else right before the view
   (race_draw_execute). The cars that cast (spec_ombres 8): every car the view draws with Shadows 2 or more; a car
   seen from its own cockpit (ours, the monitor's watched one) only with Shadows 3 or more. */
static void shadow_maps_exec(void) {
    int level = shadows_level(), k;
    if (!g_dp.view || g_dp.shadows_done) return;
    g_dp.shadows_done = 1;
    /* The port's rain on the cars: its tiled maps' steps (~Rain Car Drops, rainfx.h), the water on the followed car's
       glass (~Rain Windscreen) */
    rainfx_maps_frame();
    rainfx_glass_frame(g_dp.watch_ai >= 0 ? 1 + g_dp.watch_ai : 0, g_dp.cockpit_view, g_dp.eye);
    /* The port's clouds' shadow map (~Cloud Shadows) and sun cascades (~Dynamic Shadows), from the main view's camera:
       its LOD and its cars. */
    sky_cloud_shadow_render(g_dp.eye);
    if (track_sun_shadows_on()) {
        track_set_lens(g_dp.lens[0], g_dp.lens[1]);
        track_set_view_range(g_dp.range[0], g_dp.range[1]);
        if (g_dp.cockpit_view) spin_set_view(SPIN_VIEW_COCKPIT);
        g_x_eye = g_dp.eye;
        g_x_target = g_dp.target;
        track_sun_shadows(g_dp.eye, sun_cars_exec, 0);
        g_x_eye = g_x_target = 0;
        if (g_dp.attached) spin_set_view(SPIN_VIEW_OUTSIDE);
    }
    /* The port's cars' cover map (~Rain Car Shelter), from the main view's camera: its LOD and its cars, as they are drawn
       (spin.c's cover pass adds a car's outside body in a cockpit view). */
    if (track_car_cover_on()) {
        track_set_lens(g_dp.lens[0], g_dp.lens[1]);
        track_set_view_range(g_dp.range[0], g_dp.range[1]);
        if (g_dp.cockpit_view) spin_set_view(SPIN_VIEW_COCKPIT);
        g_x_eye = g_dp.eye;
        g_x_target = g_dp.target;
        {
            /* The main view's pictures, which alone read the map: a car they cannot show anything of is left out of it. */
            MainView mv[3];
            int n = main_views(mv), i;
            track_car_cover_view(0, 0, 0, 0, 0);
            for (i = 0; i < n; i++) track_car_cover_view(g_dp.eye, mv[i].target, mv[i].have_up ? mv[i].up : 0, mv[i].rect[2], mv[i].rect[3]);
        }
        track_car_cover(g_dp.eye, sun_cars_exec, 0);
        g_x_eye = g_x_target = 0;
        if (g_dp.attached) spin_set_view(SPIN_VIEW_OUTSIDE);
    }
    if (level <= 0) return;
    shadows_cars_begin();
    if (shadows_moving_allowed()) {
        for (k = 0; k < g_dp.ncars; k++) {
            const DrawCar *c = &g_dp.car[k];
            if (c->ai == g_dp.mon_watch && g_dp.mon_cockpit && level < 3) continue;
            shadow_car_add(k, 1 + c->ai, c->body, c->pos, c->rot);
        }
        if (g_dp.sc_on) {
            float pos[3];
            memcpy(pos, g_dp.sc_pos, sizeof(pos));
            spin_use_body(g_dp.sc_body);
            pos[1] += spin_ground_lift();
            spin_use_body(0);
            shadow_car_add(g_dp.ncars, -2, g_dp.sc_body, pos, g_dp.sc_rot);
        }
        if (g_dp.player_vis && (!g_dp.cockpit_view || level >= 3)) shadow_car_add(-1, 0, 0, g_dp.player_pos, g_dp.player_rot);
        {
            /* The knocked-off pieces that have a shadow of their own (spec_ombres 1.4). */
            ShadowSpec spec;
            float c[3], w[3], r;
            int n, k;
            for (n = 0; n < g_dp.npieces; n++) {
                const DrawPiece *d = &g_dp.piece[n];
                if (!d->shadow || !spin_piece_shadow(d->body, d->bit, &spec, c, &r)) continue;
                for (k = 0; k < 3; k++) w[k] = d->pos[k] + d->rot[k] * c[0] + d->rot[3 + k] * c[1] + d->rot[6 + k] * c[2];
                shadows_car(SHADOW_DEBRIS_INDEX + n, -3, &spec, w, r, d->rot);
            }
        }
    }
    track_set_lens(g_dp.lens[0], g_dp.lens[1]);
    track_set_view_range(g_dp.range[0], g_dp.range[1]);
    if (g_dp.cockpit_view) spin_set_view(SPIN_VIEW_COCKPIT);
    if (g_dp.have_up) track_set_camera_up(g_dp.up);
    g_x_eye = g_dp.eye;
    g_x_target = g_dp.target;
    track_shadow_maps(g_dp.w, g_dp.h, g_dp.eye, g_dp.target, shadow_car_draw, 0);
    g_x_eye = g_x_target = 0;
    if (g_dp.attached) spin_set_view(SPIN_VIEW_OUTSIDE);
}

/* The followed car is in the pit lane (ours by its triggers, an AI by its waypoint branch). */
static int followed_in_lane(void) {
    AiIncident inc;
    ReplayView v;
    if (rp_view(g_follow_ai, &v)) return v.in_pits;
    if (g_follow_ai < 0) return g_in_pits;
    return ai_incident(g_follow_ai, &inc) && inc.where == 2;
}

/* "Allow Swingman in Pitlane" off: our car in the lane shows the TV cockpit instead, until it leaves the lane. */
static int swingman_barred(void) {
    return g_follow_ai < 0 && g_in_pits && settings_value("Allow Swingman in Pitlane", 1) < 0.5f;
}

/* Swingman: the car's own yaw and pitch plus OrientationOffset, smoothed at OrientationRate. */
/* The swingman's orientation offset (pitch, heading) and radius: the commands' when they moved them, else the file's;
   the radius held to the car's RadiusLimits. */
static void swing_ori(const LocalCam *c, float *pitch, float *head) {
    *pitch = g_swing_set ? g_swing_ori[0] : c ? c->ori[0] : -0.2f;
    *head = g_swing_set ? g_swing_ori[1] : c ? c->ori[1] : 0;
}

static float swing_radius(const LocalCam *c) {
    float r = g_swing_set ? g_swing_r : c && c->radius > 0.5f ? c->radius : 6.5f;
    if (g_swing_set && c && c->radius_limits[1] > c->radius_limits[0]) r = sim_fmaxf(c->radius_limits[0], sim_fminf(c->radius_limits[1], r));
    return r;
}

static void swingman_step(float dt) {
    const LocalCam *c = local_cam("SWINGMAN");
    float op, oh, yaw, pitch;
    swing_ori(c, &op, &oh);
    yaw = cam_heading() + oh;
    pitch = sim_asinf(sim_fmaxf(-1.0f, sim_fminf(1.0f, -g_frot[7]))) + op;
    if (!g_eye_valid) {
        g_swing_yaw = yaw;
        g_swing_pitch = pitch;
        g_eye_valid = 1;
        return;
    }
    g_swing_yaw = smooth_angle(g_swing_yaw, yaw, c ? c->rate[1] : 2.25f, dt);
    g_swing_pitch = smooth_angle(g_swing_pitch, pitch, c ? c->rate[0] : 1.25f, dt);
}

static int label_project(const float p[3], float w, float h, float *sx, float *sy);

/* "camlog": the frame's real time, the session clock (the replay's time while a replay plays), the lead of the drawn
   poses (0 for replayed poses), the view, the watched car's origin in the picture (pixels; "out" past its margins), its
   distance and the vertical field, then the camera's line of sight and its eye in the car's axes (x left, y up, z back):
   a camera that moves with the car keeps the car still or moving smoothly in the picture, and an attached camera keeps
   both steady. */
static void camlog_frame(float w, float h) {
    float sx = 0, sy = 0, d[3], f[3], e[3], len;
    char line[400];
    int k, in, replayed = rp_on();
    for (k = 0; k < 3; k++) {
        d[k] = g_fpos[k] - g_dp.eye[k];
        f[k] = g_dp.target[k] - g_dp.eye[k];
        e[k] = g_dp.eye[k] - g_fpos[k];
    }
    len = sqrtf(dot3f(f, f));
    if (len > 1e-6f)
        for (k = 0; k < 3; k++) f[k] /= len;
    in = label_project(g_fpos, w, h, &sx, &sy);
    snprintf(line, sizeof(line),
             "camlog: us %llu clock %.5f lead %.5f view %s car %d at %.3f %.3f px%s dist %.3f fov %.4f sight %.6f %.6f %.6f eye %.4f %.4f %.4f",
             (unsigned long long)thread_now_us(), replayed ? replay_time() : (double)g_clock, replayed ? 0.0 : (double)g_shown_lead,
             race_camera_name(), g_follow_ai, sx, sy, in ? "" : " out",
             sqrtf(dot3f(d, d)), g_dp.lens[0], g_frot[0] * f[0] + g_frot[1] * f[1] + g_frot[2] * f[2],
             g_frot[3] * f[0] + g_frot[4] * f[1] + g_frot[5] * f[2], g_frot[6] * f[0] + g_frot[7] * f[1] + g_frot[8] * f[2],
             g_frot[0] * e[0] + g_frot[1] * e[1] + g_frot[2] * e[2], g_frot[3] * e[0] + g_frot[4] * e[1] + g_frot[5] * e[2],
             g_frot[6] * e[0] + g_frot[7] * e[1] + g_frot[8] * e[2]);
    {
        /* The car's heading as drawn and as its last tick left it (an AI's, or the player's under the AI; rad, about
           the vertical), its yaw rate carried to the drawing (rad/s) and the time since that tick: a heading that jumps
           in the ticks is the simulation's, one that jumps only as drawn is the carry's or the frame's clock's (PORTING
           "Body yaw jerks under Vita3K"). */
        float tr[9], tw[3], since = 0;
        size_t n = strlen(line);
        if (!replayed && ai_tick_state(g_follow_ai, tr, tw, &since))
            snprintf(line + n, sizeof(line) - n, " yaw %.6f tick %.6f w %.5f since %.5f", sim_atan2f(g_frot[6], g_frot[8]), sim_atan2f(tr[6], tr[8]),
                     tw[1], since);
    }
    glview_log(line);
}

static float g_test_look[2]; /* test word "look=P,H" (main.c): the view raised by P degrees and turned by H */
static int g_test_look_on;

void race_test_look(float pitch, float heading) {
    g_test_look[0] = pitch * 0.017453293f;
    g_test_look[1] = heading * 0.017453293f;
    g_test_look_on = 1;
}

static float g_test_view[6]; /* test word "viewat=EX,EY,EZ,TX,TY,TZ" (main.c): the eye and the target in the watched car's space */
static int g_test_view_on;
void race_test_car_solo(int on) {
    g_test_car_solo = on;
    track_test_car_solo(on);
}

void race_test_view_world(const float v[6]) {
    memcpy(g_test_view, v, sizeof(g_test_view));
    g_test_view_on = 2;
}

void race_test_view(const float v[6]) {
    memcpy(g_test_view, v, sizeof(g_test_view));
    g_test_view_on = 1;
}

void race_test_view_off(void) {
    g_test_view_on = 0;
}

int race_wiper_reload(void) {
    PhysPartModel pm;
    if (!spin_wipers_reload()) return 0;
    /* what a model loaded again under way needs (race_net_vehicle) */
    crew_liveries();
    cockpit_reserve_mirror();
    if (spin_part_model(0, &pm)) phys_set_part_model(&pm);
    return 1;
}

static void view_axes(const float eye[3], const float target[3], const float *up, float f[3], float r[3], float u[3]);

int race_view_ray(float px, float py, float o[3], float d[3]) {
    float f[3], r[3], u[3], w[3], t, aspect, sx, sy;
    int i, a;
    if (g_dp.w < 2.0f || g_dp.h < 2.0f) return 0;
    view_axes(g_dp.eye, g_dp.target, g_dp.have_up ? g_dp.up : 0, f, r, u);
    aspect = g_dp.w / g_dp.h;
    t = sim_tanf(track_lens_fov(g_dp.lens[0]) * 0.5f * 0.017453293f);
    sx = (2.0f * (px - g_dp.x) / g_dp.w - 1.0f) * t * aspect;
    sy = (1.0f - 2.0f * (py - g_dp.y) / g_dp.h) * t;
    for (a = 0; a < 3; a++) w[a] = f[a] + r[a] * sx + u[a] * sy;
    t = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (t < 1e-6f) return 0;
    for (i = 0; i < 3; i++) {
        o[i] = d[i] = 0.0f;
        for (a = 0; a < 3; a++) {
            o[i] += g_frot[3 * i + a] * (g_dp.eye[a] - g_fpos[a]);
            d[i] += g_frot[3 * i + a] * w[a] / t;
        }
    }
    return 1;
}

/* Test word "campath=FILE" (port tool, the trailer's moving cameras): keys, one a line, "T MODE EX EY EZ TX TY TZ [FOV
   [EASE]]" ('#' a comment): at the session's clock T s, the eye and the target in the world (MODE w) or in the watched
   car's space (MODE c), the vertical field of view in degrees (0: the camera's own). Between two keys the view follows a
   Catmull-Rom curve through the keys, each key placed for the frame (a car's key moves with the car); EASE 1 eases the
   segment that starts at that key in and out. Held before the first key and after the last. */
#define CAMPATH_MAX 64
typedef struct CamKey {
    float t, v[6], fov;
    int car, ease;
} CamKey;
static CamKey g_campath[CAMPATH_MAX];
static int g_campath_n;

int race_test_campath(const char *path) {
    FILE *f = fopen(path, "rb");
    char line[256];
    g_campath_n = 0;
    if (!f) return 0;
    while (g_campath_n < CAMPATH_MAX && fgets(line, sizeof(line), f)) {
        CamKey *k = &g_campath[g_campath_n];
        char mode[8];
        float fov = 0;
        int ease = 0, got;
        if (line[0] == '#') continue;
        got = sscanf(line, "%f %7s %f %f %f %f %f %f %f %d", &k->t, mode, &k->v[0], &k->v[1], &k->v[2], &k->v[3], &k->v[4],
                     &k->v[5], &fov, &ease);
        if (got < 8) continue;
        k->car = mode[0] == 'c' || mode[0] == 'C';
        k->fov = got >= 9 ? fov : 0;
        k->ease = got >= 10 ? ease : 0;
        g_campath_n++;
    }
    fclose(f);
    return g_campath_n;
}

static void campath_place(const CamKey *k, float out[6]) {
    int a;
    for (a = 0; a < 3; a++) {
        if (k->car) {
            out[a] = g_fpos[a] + g_frot[a] * k->v[0] + g_frot[3 + a] * k->v[1] + g_frot[6 + a] * k->v[2];
            out[3 + a] = g_fpos[a] + g_frot[a] * k->v[3] + g_frot[3 + a] * k->v[4] + g_frot[6 + a] * k->v[5];
        } else {
            out[a] = k->v[a];
            out[3 + a] = k->v[3 + a];
        }
    }
}

/* The path's eye and target at the clock t, the session's double (the frame's drawn clock: until 27 November 2026 its
   float, which moved the path by the float's steps late in a session); returns the field of view (0: the camera's). */
static float campath_view(double t, float eye[3], float target[3]) {
    const CamKey *k = g_campath;
    int n = g_campath_n, i = 0, a, idx[4];
    float p[4][6], s, s2, s3, d;
    if (n == 1 || t <= k[0].t || t >= k[n - 1].t) {
        const CamKey *e = n == 1 || t <= k[0].t ? &k[0] : &k[n - 1];
        campath_place(e, p[0]);
        memcpy(eye, p[0], 3 * sizeof(float));
        memcpy(target, p[0] + 3, 3 * sizeof(float));
        return e->fov;
    }
    while (i + 2 < n && t >= k[i + 1].t) i++;
    d = k[i + 1].t - k[i].t;
    s = d > 1e-6f ? (t - k[i].t) / d : 1.0f;
    if (k[i].ease) s = s * s * (3.0f - 2.0f * s);
    /* A key with EASE 1 starts a shot: the curve never reaches over it into the shot before or after (each shot's
       keys alone shape it). Nor does it take as a neighbour a key of the other space than the segment's end beside it:
       a world key against a car's key placed for the frame stands as far from it as the car went (hundreds of metres
       a few seconds after the start), and its share of the curve (-s (1 - s)^2 / 2) carried the camera that far
       ahead of the car it was keyed to (the trailer's first takes, 24 November 2026: the camera ran ahead of its car
       as it accelerated, into the grass of the first chicane, then came back by the segment's end). */
    idx[0] = i > 0 && !k[i].ease && k[i - 1].car == k[i].car ? i - 1 : i;
    idx[1] = i;
    idx[2] = i + 1;
    idx[3] = i + 2 < n && !k[i + 2].ease && k[i + 2].car == k[i + 1].car ? i + 2 : i + 1;
    for (a = 0; a < 4; a++) campath_place(&k[idx[a]], p[a]);
    s2 = s * s;
    s3 = s2 * s;
    for (a = 0; a < 6; a++) {
        float v = 0.5f * (2.0f * p[1][a] + (p[2][a] - p[0][a]) * s + (2.0f * p[0][a] - 5.0f * p[1][a] + 4.0f * p[2][a] - p[3][a]) * s2 +
                          (3.0f * p[1][a] - p[0][a] - 3.0f * p[2][a] + p[3][a]) * s3);
        if (a < 3) eye[a] = v;
        else target[a - 3] = v;
    }
    if (k[i].fov > 0 && k[i + 1].fov > 0) return k[i].fov + (k[i + 1].fov - k[i].fov) * s;
    return k[i].fov > 0 ? k[i].fov : k[i + 1].fov;
}

/* Port tool: the main view's camera and its clip planes (before Auto Detail Framerate's f) said in the log whenever they
   change, the "view planes" lines of the far planes' survey (spec_reglages 4.3). */
static void view_planes_said(void) {
    static char said[40];
    static float said_near = -1.0f, said_far = -1.0f;
    const char *name = race_camera_name();
    char line[200];
    if (g_cam_thumbs || (strcmp(said, name) == 0 && said_near == g_dp.lens[1] && said_far == g_dp.range[0])) return;
    str_copy(said, sizeof(said), name);
    said_near = g_dp.lens[1];
    said_far = g_dp.range[0];
    snprintf(line, sizeof(line), "view planes: %s near %.3f far %.1f (the scene's MAINVIEW far %.1f)", name, (double)said_near, (double)said_far,
             (double)track_main_view_far());
    glview_log(line);
}

/* The view's camera as the steps and the sounds read it, and the picture to draw (race_draw_execute). */
static void prepare_view(float x, float y, float w, float h, const float eye0[3], const float target0[3]) {
    float eye[3], target[3];
    view_planes_said();
    memcpy(eye, eye0, sizeof(eye));
    memcpy(target, target0, sizeof(target));
    if (g_test_look_on) {
        /* Port tool (the sky's pictures): the line of sight's height and heading moved, world y up. */
        float f[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]}, hl, el, az, len;
        len = sqrtf(dot3f(f, f));
        hl = sqrtf(f[0] * f[0] + f[2] * f[2]);
        el = sim_atan2f(f[1], hl) + g_test_look[0];
        az = sim_atan2f(f[2], f[0]) + g_test_look[1];
        if (el > 1.5f) el = 1.5f;
        target[0] = eye[0] + len * sim_cosf(el) * sim_cosf(az);
        target[1] = eye[1] + len * sim_sinf(el);
        target[2] = eye[2] + len * sim_cosf(el) * sim_sinf(az);
    }
    if (!(drone_on() && !g_cam_thumbs) && (g_free || g_cam_move[0] != 0 || g_cam_move[1] != 0 || g_cam_move[2] != 0)) {
        /* The free view's angles and offset (or the frame's Cam Move with it off) on the camera's own axes: heading about
           its up, pitch about its right, bank about its line of sight; the offset along its right, up and forward. */
        float f[3], u[3], r[3], f1[3], u1[3], len;
        static const float up0[3] = {0, 1.0f, 0};
        int k;
        for (k = 0; k < 3; k++) f[k] = target[k] - eye[k];
        len = sqrtf(dot3f(f, f));
        if (len < 1e-6f) len = 1.0f;
        for (k = 0; k < 3; k++) f[k] /= len;
        memcpy(u, g_dp.have_up ? g_dp.up : up0, sizeof(u));
        /* The picture's right is up x forward in the game's world (its x axis points left). */
        cross3f(u, f, r);
        len = sqrtf(dot3f(r, r));
        if (len > 1e-6f) {
            for (k = 0; k < 3; k++) r[k] /= len;
            cross3f(f, r, u);
            for (k = 0; k < 3; k++) eye[k] += r[k] * g_cam_move[0] - u[k] * g_cam_move[1] + f[k] * g_cam_move[2];
            if (g_free) {
                float ch = sim_cosf(g_free_ang[1]), sh = sim_sinf(g_free_ang[1]), cp = sim_cosf(g_free_ang[0]), sp = sim_sinf(g_free_ang[0]);
                float cb = sim_cosf(g_free_ang[2]), sb = sim_sinf(g_free_ang[2]);
                for (k = 0; k < 3; k++) eye[k] += r[k] * g_free_off[0] + u[k] * g_free_off[1] + f[k] * g_free_off[2];
                for (k = 0; k < 3; k++) {
                    float fh = f[k] * ch + r[k] * sh, rh = r[k] * ch - f[k] * sh;
                    f1[k] = fh * cp + u[k] * sp;
                    u1[k] = u[k] * cp - fh * sp;
                    r[k] = rh;
                }
                for (k = 0; k < 3; k++) {
                    u[k] = u1[k] * cb + r[k] * sb;
                    f[k] = f1[k];
                }
                memcpy(g_dp.up, u, sizeof(g_dp.up));
                g_dp.have_up = 1;
                if (g_dp.lens[0] > 0) g_dp.lens[0] *= g_free_zoom;
            }
            for (k = 0; k < 3; k++) target[k] = eye[k] + f[k];
        }
    }
    if (g_test_view_on) {
        /* Test word "viewat=" (port tool, the soft pieces' pictures): an eye and a target in the watched car's space. */
        int a;
        for (a = 0; a < 3; a++) {
            eye[a] = g_fpos[a] + g_frot[a] * g_test_view[0] + g_frot[3 + a] * g_test_view[1] + g_frot[6 + a] * g_test_view[2];
            target[a] = g_fpos[a] + g_frot[a] * g_test_view[3] + g_frot[3 + a] * g_test_view[4] + g_frot[6 + a] * g_test_view[5];
            /* "viewworld=" (the puddles' and the roofs' pictures): the eye and the target in the world */
            if (g_test_view_on == 2) eye[a] = g_test_view[a], target[a] = g_test_view[3 + a];
        }
        g_dp.have_up = 0;
    }
    if (g_campath_n) {
        /* Test word "campath=" (the trailer's moving cameras): at the frame's drawn clock, the clock of the poses its
           car's keys are placed on (the cameras' rule, cameras_frame). Until 26 November 2026 at the steps' clock: the
           path moved by steps of 1/60 s while the car moved every frame. */
        float fov = campath_view(g_clock + follow_lead(), eye, target);
        if (fov > 0) g_dp.lens[0] = fov;
        g_dp.have_up = 0;
    }
    if (g_test_car_solo) {
        /* Test word "carsolo": the near plane 8 m short of the watched car and its meshes drawn as from 4 m, however far
           the camera (a long lens from far above keeps the depth's precision and the near detail); the view's up is the
           car's rear (its +z), so that a camera over the car draws it in its own frame, nose down. */
        float dx = eye[0] - g_fpos[0], dy = eye[1] - g_fpos[1], dz = eye[2] - g_fpos[2];
        float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d > 16.0f) g_dp.lens[1] = d - 8.0f;
        g_car_solo_lod = d > 4.0f ? d / 4.0f : 1.0f;
        g_dp.up[0] = g_frot[6];
        g_dp.up[1] = g_frot[7];
        g_dp.up[2] = g_frot[8];
        g_dp.have_up = 1;
    }
    if (!g_cam_thumbs) {
        /* The view shown, for the drone camera's start (drone_begin): its eye's move since the picture before, when that
           was a frame ago. */
        uint64_t now = thread_now_us();
        float t = g_dv_ok && now > g_dv_us ? (float)((double)(now - g_dv_us) * 1e-6) : 0.0f;
        int k;
        for (k = 0; k < 3; k++) {
            g_dv_vel[k] = t > 0.0f && t < 0.1f ? (eye[k] - g_dv_eye[k]) / t : 0.0f;
            g_dv_eye[k] = eye[k];
            g_dv_target[k] = target[k];
            g_dv_up[k] = g_dp.have_up ? g_dp.up[k] : k == 1 ? 1.0f : 0.0f;
        }
        g_dv_fov = g_dp.lens[0];
        g_dv_us = now;
        g_dv_ok = 1;
    }
    memcpy(g_view_eye, eye, sizeof(g_view_eye));
    memcpy(g_view_target, target, sizeof(g_view_target));
    /* The view's up: the camera's own (a tilted or rolled one), else the world's. */
    g_view_up[0] = g_dp.have_up ? g_dp.up[0] : 0.0f;
    g_view_up[1] = g_dp.have_up ? g_dp.up[1] : 1.0f;
    g_view_up[2] = g_dp.have_up ? g_dp.up[2] : 0.0f;
    g_view_valid = 1;
    sound_listener(eye, target, race_camera_inside());
    {
        /* The camera manager's listener (sub_43C7B0, spec_son 13.6): a trackside camera gives its ListenerPos (else its
           position) and its ListenerVol, and its own velocity; the vehicle's cameras give the watched car's velocity. */
        const TrackCam *tc = g_view_tc;
        g_view_tc = 0;
        if (tc) sound_listener_cam(tc->lpos_set ? tc->lpos : 0, 0, tc->lvol);
        else sound_listener_cam(0, drone_on() && !g_cam_thumbs ? g_drone_vel : g_fvel, 1.0f);
    }
    g_dp.view = 1;
    g_dp.shadows_done = 0;
    g_dp.x = x;
    g_dp.y = y;
    g_dp.w = w;
    g_dp.h = h;
    memcpy(g_dp.eye, eye, sizeof(g_dp.eye));
    memcpy(g_dp.target, target, sizeof(g_dp.target));
    track_sky_camera(eye);
    if (g_camlog && !g_cam_thumbs) camlog_frame(w, h);
}

/* g7: the game's display mode of the watched car for a camera (sub_439780): nosecam 3, cockpit 1, TV cockpit 2, any
   other 0 (spec_retros_cockpit 3.1). */
static int disp_mode_of(int cam) {
    if (g_spectator || g_camera == CAM_TRACKSIDE) return 0;
    return cam == CAM_NOSE ? 3 : cam == CAM_COCKPIT ? 1 : cam == CAM_TV_COCKPIT ? 2 : 0;
}

/* g7: the rear view is drawn (sub_4342E0, spec_perf 1.3): nosecam, cockpit and TV cockpit with Rearview, the swingman
   with Allow Rearview In Swingman; never an onboard or the track's cameras. */
static int rear_view_on(int cam) {
    if (g_spectator || g_camera == CAM_TRACKSIDE) return 0;
    if (cam == CAM_NOSE || cam == CAM_COCKPIT || cam == CAM_TV_COCKPIT) return (int)settings_value("Rearview", 1.0f) != 0;
    if (cam == CAM_SWINGMAN) return settings_value("Allow Rearview In Swingman", 0.0f) != 0.0f;
    return 0;
}

/* The rear view's camera (spec_retros_cockpit 1.3 to 1.5): MirrorPos of the watched car looking back with the car's
   up, Rearview Height high; in the cockpit with Moving Rearview, the eye (Eyepoint, the head, Mirror Adjustment, the
   seat and the vibration) reflected in the mirror's plane: bit 1 the camera there, bit 2 its aim at the mirror's centre
   and the field the mirror makes. The game's fill of the map when the view goes off. */
static void mirror_prepare(int cam) {
    static int was_on;
    GlTarget *t;
    float local[3], back[3], up[3], vfov;
    static const float rear[3] = {0, 0, 1}, car_up[3] = {0, 1, 0};
    int k, on = rear_view_on(cam), bits = (int)settings_value("Moving Rearview", 3.0f);
    g_dp.mirror = 0;
    if (!on) {
        if (was_on) cockpit_mirror_off();
        was_on = 0;
        return;
    }
    was_on = 1;
    if (track_gpu_test() & 2) return; /* ~GPU Test (or its cycle) of the last 3D picture */
    if (!cockpit_mirror(&t, local)) return;
    /* The mirror's pose (spec_retros_cockpit 1.3 to 1.5; sub_58E350): MirrorPos looking back; Mirror Adjustment and the
       seat (spec_commandes 8: g_mir_adj, g_seat, the commands' live values) move only the eye Moving Rearview reflects. */
    memcpy(local, g_vc->mirror_pos, sizeof(local));
    memcpy(back, rear, sizeof(back));
    memcpy(up, car_up, sizeof(up));
    vfov = settings_value("Rearview Height", 14.0f);
    if (cam == CAM_COCKPIT && bits != 0 && g_vc->mirror.valid) {
        /* Moving Rearview (bit 4 leaves out a head tracker's moves: the port has none, it changes nothing). */
        float eye[3], dp[3], dr[3], v;
        head_now(cam, dp, dr);
        add3(g_eyepoint, dp, eye);
        eye[0] += g_mir_adj[0];
        eye[1] += g_mir_adj[1] + g_seat[1];
        eye[2] += g_seat[0];
        add3(eye, g_vib_local, eye);
        if (rv_moving(&g_vc->mirror, eye, bits, local, back, up, &v) == 2) vfov = v * 57.2957795f;
    }
    cam_point(local, g_dp.mirror_eye);
    {
        float d[3];
        cam_dir(back, d);
        for (k = 0; k < 3; k++) g_dp.mirror_target[k] = g_dp.mirror_eye[k] + d[k];
        cam_dir(up, g_dp.mirror_up);
    }
    g_dp.mirror_lens[0] = settings_value("Rearview Width", 64.0f);
    g_dp.mirror_lens[1] = vfov;
    g_dp.mirror_lens[2] = settings_value("Rearview_Front_Clip", 0.5f);
    g_dp.mirror_lens[3] = settings_value("Rearview_Back_Clip", 0.0f);
    g_dp.mirror_t = t;
    g_dp.mirror = 1;
}

static void view_axes(const float eye[3], const float target[3], const float *up, float f[3], float r[3], float u[3]);

/* The mirror is a second full scene into the 1024x64 map, drawn every frame before the main view, as the game does
   (spec_perf 1.4); its cost is held down by the game's own rules: LOD x 0.5, the SCN's rear far plane, no shadows, and
   Rearview Cull. The other cars are culled against the mirror's camera. */
static void mirror_exec(void) {
    GlTarget *t = g_dp.mirror_t;
    /* the "perf" lines' zone of the rear view (gfx_gpu_zone; its sky the sky's) */
    int zone = gfx_gpu_zone(GFX_ZONE_MIRROR);
    glview_target_bind(t, 0);
    track_set_mirror_lens(g_dp.mirror_lens[0], g_dp.mirror_lens[1], g_dp.mirror_lens[2], g_dp.mirror_lens[3]);
    g_x_eye = g_dp.mirror_eye;
    g_x_target = g_dp.mirror_target;
    track_set_camera_up(g_dp.mirror_up);
    track_draw(0, 0, (float)t->w, (float)t->h, g_dp.mirror_eye, g_dp.mirror_target, draw_mirror_cars_exec, 0);
    g_x_eye = g_x_target = 0;
    if (port_on(PORT_RAIN_MIRROR_DROPS)) {
        /* ~Rain Mirror Drops (rainfx.h): the drops over the rear view just drawn, in its map */
        RainMirrorIn mi;
        float f[3], r[3], u[3];
        memset(&mi, 0, sizeof(mi));
        view_axes(g_dp.mirror_eye, g_dp.mirror_target, g_dp.mirror_up, f, r, u);
        mi.w = t->w;
        mi.h = t->h;
        mi.eye = g_dp.mirror_eye;
        mi.fwd = f;
        mi.right = r;
        mi.up = u;
        mi.hfov = g_dp.mirror_lens[0];
        mi.vfov = g_dp.mirror_lens[1];
        mi.flip = 1;
        rainfx_mirror_draw(&mi);
    }
    glview_target_bind(0, 0);
    gfx_gpu_zone(zone);
}

static void push_signals(void) {
    int count = 0, lit = 0, mode = 0;
    int closed = 0;
    if (g_active) {
        mode = race_start_lights(&count, &lit);
        /* The exit lamp: the pit exit's light (pit_exit_open). */
        closed = !pit_exit_open();
    }
    track_set_signals(mode, lit, closed);
}

/* The instruments of the watched car (sub_5687C0), every frame whatever the camera (spec_aiguilles 1.3, spec_lcd_tableau
   3): its type decides what powers them and what the LCD shows.
   - the player's car (type 0): powered by the ignition switch (on once the starter is launched, still on when the engine
     stalls, off with the Ignition command); the LCD shows the page;
   - an AI car (types 1, 2): powered while its engine runs; the LCD shows pages 0, 1 and 6 with its own data, "... N/A"
     for pages 2 to 5;
   - a replay, instant replay included (type 3): powered while the recorded rpm is above 0, gear and speed only; the LCD
     stays on its background. */
static void instruments(int ai, const AiDash *ad, int inside) {
    static CockpitLcd lcd;
    CockpitValues v;
    PhysProbe probe;
    ReplayView rv;
    int kind, page = hud_page(), shown = page == 0 || page == 1 || page == 6;
    /* The watched car's own instruments: its model's set (each vehicle loads its cockpit, spec_lcd_tableau 11), current
       until the next frame's (cockpit_render draws its faces). */
    cockpit_set_use(ai >= 0 ? spin_body_cockpit(ai_body(ai)) : 0);
    phys_probe(&probe);
    memset(&v, 0, sizeof(v));
    v.rev_limit = phys_rev_limit();
    v.rev_logic = phys_rev_logic();
    v.clock = g_clock;
    v.laps = race_session_is_race() ? laps_total() : 0;
    if (ai >= 0) {
        RaceStanding st[race_field_n()];
        int n = race_standings(st, race_field_n()), k;
        kind = 1;
        v.speed = ad->speed;
        v.rpm = ad->rpm;
        /* For an AI car the game shows the player's engine temperatures and pressures and a fuel level of 0.5
           (spec_aiguilles). */
        v.water_c = probe.water_temp;
        v.oil_c = probe.oil_temp;
        v.oil_kpa = probe.oil_kpa;
        v.fuel_kpa = probe.fuel_kpa;
        v.fuel_frac = 0.5f;
        /* Its engine running (the game reads a field of the car's engine, spec_lcd_tableau 10.5). */
        v.powered = ad->rpm > 0.0f;
        v.pit_lights = ad->pit;
        v.gear = ad->gear;
        v.place = 1;
        v.vehicles = ai_count() + 1;
        v.lap = ad->laps;
        for (k = 0; k < n; k++) {
            if (st[k].ai == ai) v.place = k + 1;
        }
    } else {
        kind = 0;
        v.speed = phys_speed();
        v.rpm = probe.rpm;
        v.water_c = probe.water_temp;
        v.oil_c = probe.oil_temp;
        v.oil_kpa = probe.oil_kpa;
        v.fuel_kpa = probe.fuel_kpa;
        v.fuel_frac = phys_fuel_capacity() > 0 ? phys_fuel() / phys_fuel_capacity() : 0;
        v.powered = phys_ignition();
        v.pit_lights = g_pit_state >= PIT_REQUESTED && g_pit_state <= PIT_SERVICE;
        v.gear = phys_gear_shown();
        v.place = g_driving && ai_count() > 0 ? race_place() : 1;
        v.vehicles = g_driving && ai_count() > 0 ? ai_count() + 1 : 1;
        v.lap = g_lap;
        v.flag_blue = (race_flags(0, 0) & RACE_FLAG_BLUE) != 0;
        /* The player's car under Toggle AI Control is an AI car to its instruments (control type 1, sub_5687C0). */
        if (pl_ai()) {
            kind = 1;
            v.powered = v.rpm > 0.0f;
        }
    }
    {
        /* The status LEDs' rules on the watched car (sub_5668A0), from what the HUD reads of it. */
        RaceHud hh;
        race_hud_car(ai, &hh);
        v.overheat = hh.overheat;
        v.fuel_low = hh.fuel_low;
        v.led_fr = hh.finish_status == 3 ? 2 : hh.penalty != 0;
        v.led_fy = hh.yellow_lit;
        /* The chaser of the RPM LEDs: the watched car is the player's and its launch control is not off (sub_4B80B0). */
        v.chaser = ai < 0 && phys_launch_state() != 0;
        if (ai >= 0) {
            v.rev_limit = ad->rev_limit;
            v.rev_logic = ad->rev_logic;
        }
    }
    if (rp_view(ai, &rv)) {
        /* The gauges at the replay time. */
        kind = 3;
        v.speed = sqrtf(rv.vel[0] * rv.vel[0] + rv.vel[1] * rv.vel[1] + rv.vel[2] * rv.vel[2]);
        v.rpm = rv.engine * 9.5492966f;
        v.gear = rv.gear;
        v.powered = v.rpm > 0.0f;
        v.pit_lights = 0;
    }
    v.status_leds = v.powered && (kind == 0 || (kind == 1 && shown));
    v.place_laps = kind != 3;
    cockpit_update(&v);
    if (cockpit_lcd_wanted(inside)) {
        lcd.page = page;
        lcd.mode = LCD_EMPTY;
        lcd.pit_n = 0;
        lcd.dmg_serial = 0;
        lcd.pit_sel = -1;
        if (v.powered && kind == 0) lcd.mode = LCD_PAGE;
        else if (v.powered && kind == 1) lcd.mode = shown ? LCD_PAGE : LCD_NA;
        if (lcd.mode == LCD_PAGE) {
            RaceHud h;
            race_hud_car(ai, &h);
            hud_page_text(page, &h, ai, &lcd.text);
            /* The pit menu of the player's car (dword_756A6C), its selected line shared with the HUD. */
            if (page == 2) lcd.pit_n = race_pit_lines(lcd.pit, 28, &lcd.pit_sel);
            if (page == 3) {
                /* The damage picture composed once for the HUD and the LCD (HUDDAMAGEBKGD, sub_4B92F0). */
                unsigned serial = 0;
                if (hud_damage_picture(&h, probe.tread_zone, 0, 0, 0, &serial)) lcd.dmg_serial = serial ? serial : 1;
            }
        }
        cockpit_lcd(&lcd);
    }
}

static void *ref_block(size_t bytes) {
    return glview_block_alloc(bytes, "occlusion reference (tests)");
}

/* The instruments, the rear view's camera and the cars, read while the steps do not run (see g_dp). */
void race_offscreen_prepare(void) {
    AiDash ad;
    int ai = -1, inside;
    publish();
    g_dp.instr = g_dp.mirror = 0;
    push_signals();
    {
        /* Emulator tests: "occlref=N" in vita3k.txt, a reference picture of the views every N frames (occl.h);
           "occldump" also writes it as a picture. */
        static int ref_set;
        if (!ref_set) {
            ref_set = 1;
            occl_ref_memory(ref_block, glview_block_free);
            occl_ref_setup(glview_compat_value("occlref", 0), glview_compat_word("occldump"));
        }
        occl_ref_tick();
        if (occl_ref_on()) {
            char line[200];
            snprintf(line, sizeof(line), "occl ref frame: camera %s, watched %d, at %.1f %.1f %.1f, driving %d", race_camera_name(), g_follow_ai,
                     g_fpos[0], g_fpos[1], g_fpos[2], g_driving);
            glview_log(line);
        }
    }
    /* The game's camera tick, once a frame before any view (the rear view and the cockpit's vibration included). */
    if (g_active && (g_driving || g_monitor_seen)) cameras_frame();
    /* Once per frame, before any view: the cars every view draws. */
    if (g_active) select_visible();
    /* The cars' bodies take the steps' dents, at the time drawn (spec_deformation). */
    if (g_active) dents_frame();
    if (!g_active) return;
    if (!g_driving && !g_monitor_seen) return;
    /* The watched car's instruments (sub_5687C0 reads dword_756A64): the monitor's AI car, the car watched from ours
       while driving, or ours. */
    if (g_follow_ai >= 0 && ai_dash(g_follow_ai, &ad)) ai = g_follow_ai;
    if (ai < 0) memset(&ad, 0, sizeof(ad));
    inside = g_camera == CAM_COCKPIT;
    {
        /* g7: the frame's moving parts (spec_retros_cockpit 5, 6): the vibration's phases and the wipers moved by the
           game time of the frame's camera tick (just before), then the watched car's vibration: g = CockpitVibrationMag x
           |v - 2 w|^2, v its velocity and w its wake's mean (a replay: the recorded velocity), Mult1 for the eye's
           offset, Mult2 for its turn. */
        float q[3], w[3] = {0, 0, 0}, g;
        ReplayView rv;
        int k;
        rv_vibration_step(&g_vib, g_frame_time, settings_value("Cockpit Vibration Freq1", 31.0f), settings_value("Cockpit Vibration Freq2", 37.0f));
        spin_wipers_step(g_frame_time);
        g_frame_time = 0;
        if (!rp_view(g_follow_ai, &rv)) ai_wake_mean(g_follow_ai, w);
        for (k = 0; k < 3; k++) q[k] = g_fvel[k] - 2.0f * w[k];
        g = g_vc->vib_mag * (q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        rv_vibration(&g_vib, g, settings_value("Cockpit Vibration Mult1", 1.0f), settings_value("Cockpit Vibration Mult2", 1.0f), g_vib_local, g_vib_rot);
        /* The cockpit's eye takes the offset along the world's axes, the rear view's eye along the car's. */
        memcpy(g_vib_world, g_vib_local, sizeof(g_vib_world));
        /* The rear view, drawn before the main view, takes the watched car's display mode now. */
        g_dp.disp_mode = disp_mode_of(view_cam());
        g_dp.watch_ai = g_follow_ai;
    }
    {
        /* An AI car's instruments are branched only with Load Opponent Cockpits (spec_aiguilles 4.1, 1.3): each model
           its own set (cockpit.h; a model of the player's GEN, or ~Shared Opponent Cockpits, the player's). */
        uint64_t t0 = prof_now();
        if (ai < 0 || settings_value("Load Opponent Cockpits", 1) >= 0.5f) {
            instruments(ai, &ad, inside);
            g_dp.instr = 1;
            g_dp.inside = inside;
        }
        prof_add(PROF_COCKPIT, prof_now() - t0);
    }
    {
        /* g7: the rear view in every camera that has it (spec_perf 1.3), not only the cockpit's. */
        uint64_t t0 = prof_now();
        mirror_prepare(view_cam());
        if (g_dp.mirror) capture_cars();
        prof_add(PROF_MIRROR, prof_now() - t0);
    }
}

/* The instruments' picture and the rear view, from g_dp. */
/* WORLDREF's car (spec_scene_reflets 5.4, sub_58D060): a mode change of a car's display to 0 (outside) or 2 (TV
   cockpit) gives the mapper named WORLDREF that car's root instance. Every car but the watched one shows mode 0 (3
   when it is not on the track); the watched one its camera's. The changes of a frame are taken as the game makes them:
   the cars that become 0 in their order, then the watched one (sub_43B4C0 puts the old one back to 0 first). The
   mapper then follows that car's place. Only while the scene has a mapper. */
static void worldref_frame(void) {
    static int8_t *mode;
    static int cap, follow = -3;
    int n = ai_count(), i, watched = g_follow_ai < 0 ? -1 : g_follow_ai;
    float pos[3], rot[9], vel[3];
    if (!track_mappers()) {
        follow = -3;
        track_mapper_follow(0);
        return;
    }
    if (n + 1 > cap) {
        int8_t *grown = realloc(mode, (size_t)(n + 1));
        if (!grown) return;
        memset(grown + cap, -1, (size_t)(n + 1 - cap));
        mode = grown;
        cap = n + 1;
    }
    for (i = -1; i < n; i++) {
        int m;
        if (i == watched) continue;
        m = (i < 0 || car_ai_rival(i, pos, rot, vel)) ? 0 : 3;
        if (m == mode[i + 1]) continue;
        mode[i + 1] = (int8_t)m;
        if (m == 0) follow = i;
    }
    if (watched >= -1 && watched < n && mode[watched + 1] != (int8_t)g_dp.disp_mode) {
        mode[watched + 1] = (int8_t)g_dp.disp_mode;
        if (g_dp.disp_mode == 0 || g_dp.disp_mode == 2) follow = watched;
    }
    if (follow == -1) track_mapper_follow(g_pos);
    else if (follow >= 0 && follow < n && car_ai_rival(follow, pos, rot, vel)) track_mapper_follow(pos);
    else track_mapper_follow(0);
}

void race_offscreen_execute(void) {
    if (g_mirror_clear) {
        cockpit_mirror_clear();
        g_mirror_clear = 0;
    }
    if (g_dp.instr) {
        uint64_t t0 = prof_now();
        cockpit_render(g_dp.inside);
        prof_add(PROF_COCKPIT, prof_now() - t0);
    }
    /* g7: the game's fill of the rear view's map, when it was made or the view switched off (spec_retros_cockpit 1.1). */
    cockpit_mirror_fill();
    if (g_dp.mirror) {
        uint64_t t0 = prof_now();
        mirror_exec();
        prof_add(PROF_MIRROR, prof_now() - t0);
    }
    /* The shadow maps of the main view, when it is prepared already (after the rear view: its lens is its own). */
    shadow_maps_exec();
}

void race_offscreen(void) {
    race_offscreen_prepare();
    race_offscreen_execute();
}

/* The view's camera, lens and cars, read while the steps do not run (see g_dp). */
void race_draw_prepare(float x, float y, float w, float h, int monitor) {
    float eye[3], target[3];
    int cam;
    publish();
    g_dp.view = 0;
    push_signals();
    if (!g_active) {
        return;
    }
    /* "mpgap" (test): the remote cars as this frame draws them, at its game clock */
    if (!rp_on()) net_gap_drawn(g_clock + g_shown_lead);
    if (g_showlog && ai_count() > 0 && !rp_on()) {
        /* Test word "showlog" (port): each frame, AI car 0's move since the last frame as drawn (the game's carry to the
           frame's clock) and as its last tick left it, over the frame's time: a smooth picture moves at its speed in
           every frame. */
        static float prev_s[3], prev_t[3];
        static uint64_t prev_us;
        float s[3], t[3], r[9], ds = 0, dt_ = 0, best, prog, spd = 0;
        uint64_t now = thread_now_us();
        int k, laps;
        ai_pose_shown(0, s, r);
        ai_pose(0, t, r);
        for (k = 0; k < 3; k++) {
            ds += (s[k] - prev_s[k]) * (s[k] - prev_s[k]);
            dt_ += (t[k] - prev_t[k]) * (t[k] - prev_t[k]);
        }
        if (prev_us && now > prev_us) {
            char line[160];
            float fr = (float)(now - prev_us) / 1e6f;
            ai_timing(0, &laps, &best, &prog, &spd);
            snprintf(line, sizeof(line), "showlog: frame %.4f s, lead %.4f s, drawn %.2f m/s, port's old carry %.2f m/s, speed %.2f m/s", fr,
                     g_shown_lead, sqrtf(ds) / fr, sqrtf(dt_) / fr, spd);
            glview_log(line);
        }
        memcpy(prev_s, s, sizeof(prev_s));
        memcpy(prev_t, t, sizeof(prev_t));
        prev_us = now;
    }
    pylon_frame();
    if (glview_frame_number() != g_dir_frame) {
        g_dir_frame = glview_frame_number();
        director_frame();
    }
    if (monitor) {
        /* The monitor shows the car picked in the list (ours when none) through any camera. */
        if (g_watch >= ai_count()) g_watch = -1;
        g_monitor = 1;
        g_monitor_seen = 2;
    }
    follow_set(monitor);
    /* With "Allow Swingman in Pitlane" off, the pit lane shows TV Cockpit instead. */
    cam = view_cam();
    g_cam_now = cam;
    /* The scene's group method of the frame (spec_scene_reflets 6): the trackside cameras' Dynamic, the car's cameras'
       (cockpit, nose, TV cockpit, onboard, swingman) LinkSingle, as the game's cameras set it at each frame. */
    track_group_method(cam == CAM_TRACKSIDE && (g_tcam_count > 0 || drone_on()) ? 0x2000 : 0x1000);
    g_dp.mon_watch = g_monitor ? g_watch : -2;
    g_dp.mon_cockpit = cam == CAM_COCKPIT;
    {
        /* g7 (spec_retros_cockpit 2.1, 3): the watched car's display mode; looking back in a vehicle camera, the main view
           keeps the switches of the rear view drawn just before it; the virtual mirrors over the picture: the vehicle's
           cameras, nosecam and TV cockpit, the swingman with Allow Rearview In Swingman, the cockpit with Virtual Rearview
           In Cockpit, Rearview set, not looking back, the rear view there. */
        int rv = (int)settings_value("Rearview", 1.0f), vehicle = !g_spectator && g_camera != CAM_TRACKSIDE;
        int seen = cam == CAM_NOSE || cam == CAM_TV_COCKPIT || (cam == CAM_SWINGMAN && settings_value("Allow Rearview In Swingman", 0.0f) != 0.0f) ||
                   (cam == CAM_COCKPIT && settings_value("Virtual Rearview In Cockpit", 0.0f) != 0.0f);
        g_dp.disp_mode = disp_mode_of(cam);
        g_dp.watch_ai = g_follow_ai;
        /* The car WORLDREF follows (spec_scene_reflets 5.4), from the display modes' changes. */
        worldref_frame();
        /* spec_circuits 11.4: the suspension pulled during a replay on every car near the camera; none in a cockpit view
           for a car whose front wheels are not drawn there. */
        spin_set_susp_frame(rp_on(), vehicle && cam == CAM_COCKPIT);
        g_dp.look_rear = vehicle && g_rear_look && g_dp.mirror;
        g_dp.vmirror = vehicle && seen && rv >= 1 && rv <= 3 && !g_rear_look && !monitor && g_dp.mirror ? rv : 0;
    }
    g_dp.attached = g_dp.cockpit_view = g_dp.have_up = 0;
    {
        /* A cinematic script's walk along the grid shows its own TrackingCam (sub_55BAF0; spec_mods_seuls 6). */
        float look[2], vfov, clip[2], lod, d[3];
        int k;
        if (cinema_walk_view(eye, look, &vfov, clip, &lod)) {
            track_dir(look[0], look[1], d);
            for (k = 0; k < 3; k++) target[k] = eye[k] + d[k] * 10.0f;
            g_dp.lens[0] = vfov;
            g_dp.lens[1] = clip[0];
            g_dp.range[0] = clip[1];
            g_dp.range[1] = lod;
            prepare_view(x, y, w, h, eye, target);
            capture_cars();
            g_monitor = 0;
            return;
        }
    }
    if (cam == CAM_COCKPIT || cam == CAM_NOSE || cam == CAM_TV_COCKPIT || cam == CAM_ONBOARD) {
        const LocalCam *c = attached_cam(cam);
        float up[3];
        if (!c) c = local_cam("COCKPIT");
        attached_view(cam, eye, target, up);
        g_dp.lens[0] = attached_vfov(c->fov);
        g_dp.lens[1] = c->clip[0];
        g_dp.range[0] = vehicle_cam_far(c);
        g_dp.range[1] = c->lod;
        g_dp.attached = 1;
        g_dp.cockpit_view = cam == CAM_COCKPIT && g_follow_ai < 0;
        g_dp.speed = g_fspeed;
        g_dp.have_up = 1;
        memcpy(g_dp.up, up, sizeof(g_dp.up));
        prepare_view(x, y, w, h, eye, target);
        capture_cars();
        g_monitor = 0;
        return;
    }
    if (drone_on() && !g_cam_thumbs) {
        /* The drone camera (port choice ~Drone Camera): its eye, aim, up and lens; the near and far planes and the detail
           of the swingman's camera, the car's camera that looks from outside. */
        const LocalCam *c = local_cam("SWINGMAN");
        float up[3], fov;
        drone_view(eye, target, up, &fov, g_drone_vel);
        drone_picture(x, y, w, h);
        g_dp.lens[0] = fov;
        g_dp.lens[1] = c ? c->clip[0] : 0.1f;
        g_dp.range[0] = c ? vehicle_cam_far(c) : 2000.0f;
        g_dp.range[1] = c ? c->lod : 1.0f;
        g_dp.have_up = 1;
        memcpy(g_dp.up, up, sizeof(g_dp.up));
        prepare_view(x, y, w, h, eye, target);
        capture_cars();
        g_monitor = 0;
        return;
    }
    if (cam == CAM_TRACKSIDE && g_tcam_count > 0) {
        float fov;
        const TrackCam *c;
        trackside_view(eye, target, &fov);
        c = &g_tcam[g_tcam_cur < 0 ? 0 : g_tcam_cur];
        g_dp.lens[0] = fov;
        g_dp.lens[1] = c->clip[0];
        g_dp.range[0] = c->clip[1];
        g_dp.range[1] = c->lod;
        g_view_tc = c;
        prepare_view(x, y, w, h, eye, target);
        capture_cars();
        g_monitor = 0;
        return;
    }
    {
        /* Swingman: CameraTarget + PositionOffset on the car, orbited at Radius by the smoothed yaw and pitch. */
        const LocalCam *c = local_cam("SWINGMAN");
        float center_local[3], center[3];
        float radius = swing_radius(c);
        float yaw = g_swing_yaw + g_look_yaw, pitch = g_swing_pitch - g_look_pitch;
        if (!g_eye_valid) swingman_step(0);
        if (c) add3(g_cam_target, c->pos, center_local);
        else memcpy(center_local, g_cam_target, sizeof(center_local));
        cam_point(center_local, center);
        g_eye[0] = center[0] + radius * sim_sinf(yaw) * sim_cosf(pitch);
        g_eye[1] = center[1] - radius * sim_sinf(pitch);
        g_eye[2] = center[2] + radius * sim_cosf(pitch) * sim_cosf(yaw);
        g_dp.lens[0] = attached_vfov(c->fov);
        g_dp.lens[1] = c->clip[0];
        g_dp.range[0] = vehicle_cam_far(c);
        g_dp.range[1] = c->lod;
        prepare_view(x, y, w, h, g_eye, center);
        capture_cars();
    }
    g_monitor = 0;
}

/* The camera's axes as track_draw makes them from an eye, a target and an up (0: level with the horizon). */
static void view_axes(const float eye[3], const float target[3], const float *up, float f[3], float r[3], float u[3]) {
    float len;
    int k, have_up = up != 0;
    for (k = 0; k < 3; k++) f[k] = target[k] - eye[k];
    len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (len < 1e-6f) {
        f[0] = f[1] = 0;
        f[2] = 1;
    } else {
        for (k = 0; k < 3; k++) f[k] /= len;
    }
    if (have_up) {
        r[0] = up[1] * f[2] - up[2] * f[1];
        r[1] = up[2] * f[0] - up[0] * f[2];
        r[2] = up[0] * f[1] - up[1] * f[0];
        len = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (len < 1e-4f) have_up = 0;
        else
            for (k = 0; k < 3; k++) r[k] /= len;
    }
    if (!have_up) {
        r[0] = f[2];
        r[1] = 0;
        r[2] = -f[0];
        len = sqrtf(r[0] * r[0] + r[2] * r[2]);
        if (len < 1e-6f) {
            r[0] = 1;
            r[2] = 0;
        } else {
            r[0] /= len;
            r[2] /= len;
        }
    }
    u[0] = f[1] * r[2] - f[2] * r[1];
    u[1] = f[2] * r[0] - f[0] * r[2];
    u[2] = f[0] * r[1] - f[1] * r[0];
}

/* The main view's pictures, from g_dp, in their drawing's order. SubViews = 2 (Config.ini; spec_pc_video 9.10, read in
   the exe): while the interface's zone is narrower than the screen (three screens as one surface, or a wide screen
   with WidescreenUI 0), the main view takes the central third and two side views the left and right thirds: the same
   camera turned by plus and minus the centre's horizontal field about its own vertical axis, each a whole drawing of
   the scene with the same lens: three screens set in an arc. The whole-screen view only (the monitor's window keeps
   one); the console keeps one view (the port's choice PORT_ONE_VIEW). Each its rectangle, target and up. */
static int main_views(MainView mv[3]) {
    const UiZone *z = display_zone();
    int rect[3][4], views = 1, k;
    if (g_dp.mon_watch == -2 && !port_on(PORT_ONE_VIEW) && g_dp.x == 0.0f && g_dp.y == 0.0f && (int)g_dp.w == z->screen_w &&
        (int)g_dp.h == z->screen_h)
        views = display_subviews(z, display_keys()->sub_views, rect);
    if (views == 3) {
        float f[3], r[3], u[3];
        float a = display_hfov(track_lens_fov(g_dp.lens[0]), (float)rect[0][2], (float)rect[0][3]) * (3.14159265f / 180.0f);
        float ca = sim_cosf(a), sa = sim_sinf(a);
        int side, i;
        view_axes(g_dp.eye, g_dp.target, g_dp.have_up ? g_dp.up : 0, f, r, u);
        for (i = 0; i < 3; i++) {
            /* The left view looks to the left of the centre (towards -right), the right one to the right; the centre
               last. */
            float s = i == 0 ? -sa : sa;
            side = i < 2 ? i + 1 : 0;
            for (k = 0; k < 4; k++) mv[i].rect[k] = (float)rect[side][k];
            for (k = 0; k < 3; k++) mv[i].target[k] = side ? g_dp.eye[k] + f[k] * ca + r[k] * s : g_dp.target[k];
            memcpy(mv[i].up, u, sizeof(u));
            mv[i].have_up = 1;
        }
        return 3;
    }
    mv[0].rect[0] = g_dp.x;
    mv[0].rect[1] = g_dp.y;
    mv[0].rect[2] = g_dp.w;
    mv[0].rect[3] = g_dp.h;
    memcpy(mv[0].target, g_dp.target, sizeof(mv[0].target));
    memcpy(mv[0].up, g_dp.up, sizeof(mv[0].up));
    mv[0].have_up = g_dp.have_up;
    return 1;
}

/* One 3D view of the picture: the prepared lens and range, the car's view, the camera's up. */
static void view_draw(float x, float y, float w, float h, const float eye[3], const float target[3], const float *up) {
    /* the "perf" lines' zone of the main view (gfx_gpu_zone; its sky the sky's) */
    int zone = gfx_gpu_zone(GFX_ZONE_VIEW);
    track_set_lens(g_dp.lens[0], g_dp.lens[1]);
    track_set_view_range(g_dp.range[0], g_dp.range[1]);
    if (g_dp.cockpit_view) spin_set_view(SPIN_VIEW_COCKPIT);
    if (up) track_set_camera_up(up);
    g_x_eye = eye;
    g_x_target = target;
    track_draw(x, y, w, h, eye, target, draw_car_exec, 0);
    g_x_eye = g_x_target = 0;
    gfx_gpu_zone(zone);
}

/* ~Wet Mirror View (track.h track_wet_view): the cars of the wet ground's own view, as the main view draws them (the
   watched car in its camera's display mode, their LODs chosen from the main camera at half their distances, as the
   rear view's), without the box's outline; the others than ours only while they look big enough from the main camera
   to mirror more than a few pixels: a sphere of WV_CAR_R m over WV_CAR_SHARE of the picture's half height at least (12
   rows of 720; 102 m at the cockpit's 72.5 degrees, 425 m at a TV camera's 20). */
#define WV_CAR_R 2.5f
#define WV_CAR_SHARE (1.0f / 30.0f)
static void wet_view_cars(void *ctx) {
    float t = sim_tanf(track_lens_fov(g_dp.lens[0]) * 0.5f * (3.14159265f / 180.0f));
    (void)ctx;
    g_cars_near = WV_CAR_R / (WV_CAR_SHARE * (t > 0.01f ? t : 0.01f));
    draw_ai_exec(1);
    g_cars_near = 0.0f;
    spin_set_car_state(&g_dp.player_state);
    spin_set_watched(g_dp.player_watched);
    if (g_dp.player_watched) spin_set_display(g_dp.disp_mode, g_dp.look_rear);
    spin_set_parts_gone(g_dp.player_gone);
    if (g_dp.player_vis) draw_posed(g_dp.player_pos, g_dp.player_rot, &g_dp.player_wheels, 0);
    spin_set_parts_gone(0);
    spin_set_display(-1, 0);
    spin_set_watched(0);
}

/* The wet ground's own view before the main view (~Wet Mirror View): from the main camera (c: the centre's picture of
   three, the last), its plane the ground it looks at (under the watched car where no ground answers). */
static void wet_view_exec(const MainView *c) {
    if (!port_on(PORT_WET_MIRROR_VIEW) || !port_on(PORT_WET_REFLECTIONS)) return;
    if (g_dp.cockpit_view) spin_set_view(SPIN_VIEW_COCKPIT);
    /* the cars' LODs from the main camera (draw_posed) */
    g_x_eye = g_dp.eye;
    g_x_target = c->target;
    track_wet_view(g_dp.eye, c->target, c->have_up ? c->up : 0, g_dp.lens[0], g_dp.lens[1], g_dp.range[0], g_dp.range[1], g_fpos[1] - 0.3f,
                   c->rect[2], c->rect[3], wet_view_cars, 0);
    g_x_eye = g_x_target = 0;
}

/* The view prepared by race_draw_prepare, from g_dp. */
/* The wet look's line (~Wet Track Look and its kin, the port's: PORTING "Puddles, reflections, lamps in the rain and
   splashes (the port's own)"), "wet:" in log.txt every 5 s while the main view reads the wet look: under the player's
   car, the ground's terrain and the materials drawn there (a road of the TDF or not, its shader, whether its program
   reads the wet look), the open sky (~Rain Shelter), the wetness (~Dry Line's cell, else the game's w_off), the ponds'
   water and the puddle (~Standing Water, ~Puddles); then what the screen's reflections found since the last line (gfx.h
   gfx_wet_stats: the share of its wet pixels whose reflection was found in the last picture or in the wet ground's own
   view, how each march ended, and the luminance of what the others mirror against their surfaces'). Drawing's side
   only: it reads, writes nothing of the session. */
static void wet_line(void) {
    static uint64_t last;
    uint64_t now = thread_now_us();
    float pos[3], rot[9], vel[3], gy = 0.0f, nrm[3], pd[4], sw, open, pond;
    const TrackTerrain *ter = 0;
    char ground[480], line[2600];
    size_t n;
    GfxWetStats ws;
    int on;
    if (!port_on(PORT_WET_TRACK_LOOK) || !race_active()) return;
    on = weather_wet_on() > 0.01f || weather_rain() > 0.0f || (port_on(PORT_PUDDLES) && water_any()) || water_surface_any();
    if (!on) {
        last = 0;
        return;
    }
    if (last && now - last < 5000000u) return;
    if (!last) {
        /* the first line of a wet spell: the probes counted before it are another spell's */
        gfx_wet_stats(&ws);
        last = now;
        return;
    }
    last = now;
    phys_body(pos, rot, vel);
    /* the pure query (nothing of the track module written: the steps' own queries answer the same) */
    if (!track_surface_mt(pos[0], pos[2], pos[1] + 1.0f, &gy, nrm, &ter)) gy = pos[1];
    if (!track_wet_ground(pos[0], gy, pos[2], ground, sizeof(ground))) snprintf(ground, sizeof(ground), "none of the scene's batches holds the point");
    sw = water_surface_wet(pos[0], pos[2]);
    open = water_open(pos[0], gy + 0.05f, pos[2]);
    pond = water_depth(pos[0], pos[2]);
    sky_puddle_params(pd);
    snprintf(line, sizeof(line),
             "wet: t %.1f s, rain %.2f, the game's wetness %.2f on the path, %.2f off it; the player's car at (%.1f %.1f %.1f): the ground's terrain %s; "
             "drawn there: %s; open sky %.2f (~Rain Shelter), wetness %.2f (%s), the ponds' water %.1f mm (a puddle %.2f; the map %s)",
             (double)race_clock(), (double)weather_rain(), (double)weather_wet_on(), (double)weather_wet_off(), (double)pos[0], (double)gy, (double)pos[2],
             !ter ? "none" : ter->sound == TERRAIN_SOUND_DRY || ter->sound == TERRAIN_SOUND_WET || ter->sound == TERRAIN_SOUND_RUMBLE ? (ter->legal ? "paved (a road)" : "paved, not legal")
                                                                                                                                    : "not paved",
             ground, (double)open, (double)(sw >= 0.0f ? sw : weather_wet_off()), sw >= 0.0f ? "~Dry Line's cell" : "off the map: the game's w_off",
             (double)pond, (double)sky_puddle_at(pos[0], pos[2], pd), water_present() ? "read" : "absent");
    gfx_wet_stats(&ws);
    n = strlen(line);
    if (!ws.frames) {
        snprintf(line + n, sizeof(line) - n, "; reflections: no probe (%s)", port_on(PORT_WET_REFLECTIONS) ? "none counted since the last line" : "~Wet Reflections 0");
    } else {
        double q = ws.samples ? 100.0 / (double)ws.samples : 0.0, p = ws.pixels ? 100.0 / (double)ws.pixels : 0.0, d = ws.pixels ? 1.0 / (double)ws.pixels : 0.0;
        unsigned wv, wvf;
        double wvms;
        float wvp;
        track_wet_view_take(&wv, &wvf, &wvms, &wvp);
        snprintf(line + n, sizeof(line) - n,
                 "; the screen (%u probes, %u points): no wet look drawn %.1f %% (the sky, a mod's shader, unlit), not facing up %.1f %%, dry under a roof "
                 "or a car %.1f %%, wet %.1f %%; of the wet: puddles %.1f %%, roads of the TDF %.1f %%; their reflection found in the last picture %.1f %% "
                 "(the march's hit %.1f %%, the picture's sky %.1f %%), in the wet ground's own view %.1f %%, else the far scene along the ray's azimuth "
                 "%.1f %%, the nearest thing there %.1f %%, the horizon's light %.1f %%, no copy %.1f %%; the march in the last picture: a hit %.1f %%, "
                 "out of the picture %.1f %%, passed behind something %.1f %%, its steps run out %.1f %%, not traced %.1f %%; in the wet ground's own "
                 "view (~Wet Mirror View: %u drawn, %u not, %.2f ms each on the processor, its plane at %.2f m): a hit %.1f %%, nothing beyond the point "
                 "%.1f %%, out of its picture %.1f %%, the point hidden from its eye %.1f %%, passed behind something %.1f %%, its steps run out %.1f %%, "
                 "not traced %.1f %%; luminance: their surfaces %.3f, what they mirror %.3f (where not found %.3f), the light the water reflects %.4f",
                 ws.frames, ws.samples, ws.unread * q, ws.vertical * q, ws.dry * q, ws.pixels * q, ws.puddle * p, ws.road * p,
                 (ws.found[0] + ws.found[1]) * p, ws.found[0] * p, ws.found[1] * p, ws.found[6] * p, ws.found[2] * p, ws.found[3] * p, ws.found[4] * p,
                 ws.found[5] * p, ws.march[1] * p, ws.march[2] * p, ws.march[3] * p, ws.march[4] * p, ws.march[0] * p, wv, wvf, wv ? wvms / wv : 0.0,
                 (double)wvp, ws.mirror[1] * p, ws.mirror[2] * p, ws.mirror[3] * p, ws.mirror[4] * p, ws.mirror[5] * p, ws.mirror[6] * p,
                 ws.mirror[0] * p, ws.lum_surface * d, ws.lum_mirror * d, ws.fallback ? ws.lum_fallback / (double)ws.fallback : 0.0, ws.lum_reflected * d);
    }
    glview_log(line);
}

/* ~Rain Lens Drops (rainfx.h): the drops on the camera's lens over the main view just drawn; 1 when they are in charge
   of its drops. The kind of camera (the spec's 11.1, its choice per kind of camera): none in a closed cabin (the cockpit
   and TV cockpit views of a car whose glass's water saw it closed, else whose body covers its front tyres: spin.c's car
   kind), near on the car's other cameras (an open cockpit, the nose, the onboard and chase cameras), far on the track's
   cameras. */
static int lens_drops(void) {
    RainLensIn in;
    float f[3], r[3], u[3];
    int cam = g_cam_now, ai = g_follow_ai, body = 0;
    if (!port_on(PORT_RAIN_LENS_DROPS)) return 0;
    memset(&in, 0, sizeof(in));
    in.x = g_dp.x;
    in.y = g_dp.y;
    in.w = g_dp.w;
    in.h = g_dp.h;
    if (cam == CAM_TRACKSIDE && g_tcam_count > 0) {
        in.mode = 2;
    } else if (cam == CAM_COCKPIT || cam == CAM_TV_COCKPIT) {
        int closed = rainfx_glass_closed(ai >= 0 ? 1 + ai : 0);
        if (closed < 0) closed = spin_body_car_kind(ai >= 0 ? ai_body(ai) : 0) == 0;
        in.mode = closed ? 0 : 1;
    } else {
        in.mode = 1;
    }
    in.outside = cam != CAM_COCKPIT && cam != CAM_TV_COCKPIT;
    view_axes(g_dp.eye, g_dp.target, g_dp.have_up ? g_dp.up : 0, f, r, u);
    in.eye = g_dp.eye;
    in.fwd = f;
    in.right = r;
    in.up = u;
    in.fov_y = track_lens_fov(g_dp.lens[0]);
    /* the followed car's box: its cover keeps the rain off a camera outside it */
    if (ai >= 0 && ai < ai_count() && ai_present(ai)) {
        car_ai_pose(ai, in.car_pos, in.car_rot);
        body = ai_body(ai);
    } else {
        memcpy(in.car_pos, g_dp.player_pos, sizeof(in.car_pos));
        memcpy(in.car_rot, g_dp.player_rot, sizeof(in.car_rot));
    }
    in.have_car = spin_body_car_box(body, in.car_lo, in.car_hi);
    return rainfx_lens_draw(&in);
}

void race_draw_execute(void) {
    MainView mv[3];
    int views, k;
    if (!g_dp.view) return;
    shadow_maps_exec();
    if (track_mappers()) {
        /* The reflection mappers' maps, before the main view (sub_5EAF70 renders them before each view), from its camera. */
        static const float k_up[3] = {0, 1, 0};
        uint64_t t0 = prof_now();
        track_mappers_frame(g_dp.eye, g_dp.target, g_dp.have_up ? g_dp.up : k_up, track_lens_fov(g_dp.lens[0]), g_dp.lens[1] > 0 ? g_dp.lens[1] : 0.5f,
                            g_dp.range[0] > 0 ? g_dp.range[0] : 1000.0f);
        prof_add(PROF_MIRROR, prof_now() - t0);
    }
    g_dp.view = 0;
    /* The port's rain and drops keep out of a closed car's cabin (sky_cabin: the cockpit view of a car with a body part
       above its front tyres, the pit crew's rule). */
    sky_cabin(g_dp.mon_watch == -2 && g_dp.cockpit_view && spin_car_kind() == 0);
    /* Its pictures (main_views): the centre last, what the frame keeps of a view (the HUD's, the sounds') is the main
       one's. */
    views = main_views(mv);
    /* The wet ground's own view (~Wet Mirror View), into its target before the world's picture opens */
    if (views > 0) wet_view_exec(&mv[views - 1]);
    /* The world's part of the frame (~Tone Mapping: its picture of floating point, glview_world): the views, the
       effects over them and their copies; the debug overlay and the HUD are the interface's. */
    glview_world(1, g_dp.x, g_dp.y, g_dp.w, g_dp.h);
    for (k = 0; k < views; k++)
        view_draw(mv[k].rect[0], mv[k].rect[1], mv[k].rect[2], mv[k].rect[3], g_dp.eye, mv[k].target, mv[k].have_up ? mv[k].up : 0);
    if (g_dp.attached) spin_set_view(SPIN_VIEW_OUTSIDE);
    /* The port's copies of the view just drawn for the next frame's wet reflections (~Wet Reflections), then its drops
       on the screen in the cockpit view (~Raindrops On Screen), over it, before the 2D. */
    if (g_dp.mon_watch == -2) {
        /* The beams in the air over it first (~Beam In Air, lights.c), each picture with its own camera: the copies hold
           them. */
        float air_rect[3 * 4];
        for (k = 0; k < views; k++) memcpy(air_rect + k * 4, mv[k].rect, 4 * sizeof(float));
        lights_air_draw(views, air_rect);
        track_scene_copy(g_dp.x, g_dp.y, g_dp.w, g_dp.h, 0);
        /* the drops on the lens (~Rain Lens Drops) where they are drawn, else the drops on the screen */
        if (!lens_drops()) sky_drops_draw(g_dp.x, g_dp.y, g_dp.w, g_dp.h, g_dp.speed, g_dp.cockpit_view);
    } else {
        /* The monitor's view (a session watched, the replays) is a main view too: its copies for its next frame's
           reflections (until 28 November 2026 it took none, and the wet ground of the monitor mirrored the horizon's
           light alone, the same flat colour everywhere: no reflection, and a bright one where the water is a mirror). */
        track_scene_copy(g_dp.x, g_dp.y, g_dp.w, g_dp.h, 0);
        /* its camera's lens takes the rain as the main view's (~Rain Lens Drops) */
        lens_drops();
    }
    /* The sky's effects over the world's picture (~Sky Haze, ~Sun Shafts, ~Lens Flare, ~Auto Exposure, ~Sky Grading:
       sky.c sky_post_frame), from the main view's cameras, for the world's pass that follows. */
    {
        float post_rect[3 * 4];
        for (k = 0; k < views && k < 3; k++) memcpy(post_rect + k * 4, mv[k].rect, 4 * sizeof(float));
        sky_post_frame(views < 3 ? views : 3, post_rect, race_camera_inside());
    }
    glview_world(0, 0, 0, 0, 0);
    shadows_debug_overlay();
    wet_line();
}

void race_draw(float x, float y, float w, float h, int monitor) {
    race_draw_prepare(x, y, w, h, monitor);
    race_draw_execute();
}

/* g7: the virtual mirrors (spec_retros_cockpit 2), right after the scene and before the HUD, whatever the HUD may show:
   the rear view's map on two triangles a mirror in the interface's zone (centre u 0.35 to 0.65, the sides 0 to 0.25 and
   0.75 to 1, turned by -0.08 and +0.08 rad), over a black frame 2 px larger drawn first. The map is drawn opaque (the
   game's MIRROR.BMP has no alpha). */
void race_virtual_mirrors(void) {
    const UiZone *z = display_zone();
    RvQuad frame[3], pic[3];
    unsigned tex = cockpit_mirror_tex();
    int n, i;
    if (!g_dp.vmirror || !tex) return;
    /* the rear view is the world's (~Tone Mapping: drawn with it, through the same curve) */
    glview_world(1, (float)z->x, (float)z->y, (float)z->w, (float)z->h);
    n = rv_virtual_quads((float)z->x, (float)z->y, (float)z->w, (float)z->h, g_dp.vmirror, 1, frame);
    rv_virtual_quads((float)z->x, (float)z->y, (float)z->w, (float)z->h, g_dp.vmirror, 0, pic);
    for (i = 0; i < n; i++) glview_draw_quad_flat(frame[i].xy, 0xFF000000u);
    glview_flush();
    gfx_blend(0);
    for (i = 0; i < n; i++) glview_draw_quad(tex, pic[i].xy, pic[i].uv, 0xFFFFFFFFu);
    glview_flush();
    gfx_blend(1);
    glview_world(0, 0, 0, 0, 0);
}

float race_speed_kph(void) {
    return phys_speed() * 3.6f;
}

const char *race_camera_name(void) {
    if (drone_on()) return "Drone";
    if (g_spectator && g_camera == CAM_TRACKSIDE) return g_tcam_cur >= 0 ? g_tcam[g_tcam_cur].name : "Spectator";
    switch (g_camera) {
    case CAM_COCKPIT: return "Cockpit";
    case CAM_NOSE: return "Nose";
    case CAM_TV_COCKPIT: return "TV Cockpit";
    case CAM_ONBOARD: return onboard_cam(g_onboard) ? onboard_cam(g_onboard)->name : "Onboard";
    case CAM_TRACKSIDE: return g_tcam_cur >= 0 ? g_tcam[g_tcam_cur].name : "Trackside";
    default: return "Swingman";
    }
}

/* Port tool, the "perf:" line: the camera of the frame just drawn, the cockpit with its rear view apart. */
int race_view_kind(void) {
    int cam = view_cam();
    if (cam == CAM_COCKPIT) return g_dp.mirror ? 0 : 1;
    return cam >= CAM_NOSE && cam <= CAM_TRACKSIDE ? cam + 1 : 1;
}

const char *race_view_kind_name(int kind) {
    static const char *const names[RACE_VIEW_KINDS] = {"cockpit+mirror", "cockpit", "nose", "tvcockpit", "onboard", "swingman",
                                                         "trackside"};
    return kind >= 0 && kind < RACE_VIEW_KINDS ? names[kind] : "?";
}

int race_camera_inside(void) {
    int cam = view_cam();
    return (g_driving || g_monitor_seen) && (cam == CAM_COCKPIT || cam == CAM_NOSE || cam == CAM_TV_COCKPIT || cam == CAM_ONBOARD);
}

int race_monitor_visible(void) {
    return g_active && !g_driving && g_monitor_seen;
}

int race_camera_group(void) {
    if (g_camera == CAM_TRACKSIDE) return g_spectator ? RACE_CAMS_SPECTATOR : RACE_CAMS_TRACKING;
    if (g_camera == CAM_ONBOARD) return RACE_CAMS_ONBOARD;
    if (g_camera == CAM_SWINGMAN) return RACE_CAMS_SWINGMAN;
    return RACE_CAMS_DRIVING;
}

int race_camera_group_ok(int group) {
    if (!g_active) return 0;
    if (group == RACE_CAMS_ONBOARD) return onboard_count() > 0;
    if (group == RACE_CAMS_SPECTATOR) return port_on(PORT_DRONE_CAMERA) || g_tcam_tracking > 0;
    if (group == RACE_CAMS_TRACKING) return g_tcam_count > 0;
    return group >= 0 && group < RACE_CAM_GROUPS;
}

void race_camera_press(int group) {
    if (!g_active) return;
    switch (group) {
    case RACE_CAMS_DRIVING: press_driving(); break;
    case RACE_CAMS_ONBOARD: press_onboard(); break;
    case RACE_CAMS_SWINGMAN: press_swingman(); break;
    case RACE_CAMS_SPECTATOR: press_spectator(); break;
    case RACE_CAMS_TRACKING: press_tracking(); break;
    default: break;
    }
}

/* Monitor, Triangle: the next group's command (driving, onboard, swingman, spectator, tracking), skipping the
   groups this car or track has no camera for. */
void race_monitor_camera(void) {
    int g = race_camera_group(), k;
    for (k = 1; k <= RACE_CAM_GROUPS; k++) {
        int n = (g + k) % RACE_CAM_GROUPS;
        if (race_camera_group_ok(n)) {
            race_camera_press(n);
            return;
        }
    }
}

const char *race_session_name(void) {
    return g_session_count ? k_session_names[session()->kind] : "";
}

/* The monitor's session time (sub_4C9790 as a landmark, spec_menus_seance_options 2.7): "-:--:--" on a test day;
   outside a race "Paused" while the session is paused (the French dictionary's "Suspendu"), else the time left
   r = end - clock + 1 as h:mm:ss once the session has begun ("0:00:00" when r <= 0, "-:--:--" before its start); a race
   never says "Paused" (its branch has no such text: paused, it keeps its laps or its progress); a race by laps
   "m/N laps" (m the most laps of any car, "N laps" before the first), by time "a/b mins" ("a.a/b.b hours" for a race of more than an hour), by both "p% complete" (the further of the two); "*"
   after it when the game's time scale is not 1: dbl_9D5C54, the factor Time Acceleration sets (spec_menus_seance_options
   2.7, spec_annexes_physique 7.1 point 10, spec_commandes 11.3), not the weather's RaceTimeScale. */
void race_session_clock(char *out, size_t cap) {
    const Session *s = session();
    size_t n;
    if (!g_session_count) {
        out[0] = 0;
        return;
    }
    if (s->kind == SES_TEST) {
        str_copy(out, cap, "-:--:--");
    } else if (s->kind != SES_RACE && (g_exit_menu || g_paused)) {
        /* "Paused", "complete", "laps", "hours", "mins" through the dictionary (sub_4C9790). Until 27 November 2026 the
           port said "Paused" in a race too. */
        str_copy(out, cap, lang_tr("Paused"));
    } else if (s->kind != SES_RACE) {
        float r = s->seconds > 0 ? CLK24(GREEN_DELAY + s->seconds - g_clock) + 1.0f : CLK24(g_clock - GREEN_DELAY);
        int sec = r > 0 ? (int)r : 0;
        if (s->seconds > 0 && r > 0 && (r >= 1920000.0f || g_clock <= GREEN_DELAY)) {
            /* Before the session's start (the clock not past it), or a time beyond the game's bound: the default text
               stays. Until 27 November 2026 the port showed the session's whole length before its start. */
            str_copy(out, cap, "-:--:--");
        } else {
            snprintf(out, cap, "%d:%.2d:%.2d", sec / 3600, sec / 60 % 60, sec % 60);
        }
    } else {
        int total = laps_total(), most = g_lap, i;
        int timed = s->seconds > 0 && s->seconds < 1920000.0f;
        float run = g_green ? g_clock - g_green_time : 0;
        for (i = 0; i < ai_count(); i++) {
            int laps = 0;
            if (!ai_present(i)) continue;
            ai_timing(i, &laps, 0, 0, 0);
            if (laps > most) most = laps;
        }
        if (total > 0 && most > total) most = total;
        if (total > 0 && timed) {
            float p = sim_fmaxf((float)most / (float)total, run / s->seconds);
            snprintf(out, cap, "%d%% %s", (int)(100.0f * sim_fminf(p, 1.0f)), lang_tr("complete"));
        } else if (total > 0) {
            if (most > 0) snprintf(out, cap, "%d/%d %s", most, total, lang_tr("laps"));
            else snprintf(out, cap, "%d %s", total, lang_tr("laps"));
        } else if (timed) {
            if (s->seconds > 3600.0f) snprintf(out, cap, "%.1f/%.1f %s", run / 3600.0f, s->seconds / 3600.0f, lang_tr("hours"));
            else snprintf(out, cap, "%d/%d %s", (int)(run / 60.0f), (int)(s->seconds / 60.0f + 0.5f), lang_tr("mins"));
        } else {
            out[0] = 0;
        }
    }
    n = strlen(out);
    if (fabsf(g_time_acc - 1.0f) > 1e-4f && n + 1 < cap) snprintf(out + n, cap - n, "*");
}

int race_session_over(void) {
    return g_over;
}

/* Private qualifying (QUICK PrivateQualifying: 0 no, 1 yes, 2 the rFm's, season's or track's PrivateQualifying): the
   monitor's session name takes " (PRIVATE)" (sub_4C94A0). */
int race_session_private(void) {
    float v;
    if (!g_active || !g_session_count || session()->kind != SES_QUALIFY) return 0;
    v = settings_value("PrivateQualifying", 2);
    if (v > 1.5f) v = scoring("PrivateQualifying", 0);
    return v > 0.5f;
}


int race_lap(void) {
    return g_lap;
}

float race_lap_time(void) {
    return g_lap_start >= 0 ? g_clock - g_lap_start : -1.0f;
}

float race_last_lap(void) {
    return g_last_lap;
}

float race_best_lap(void) {
    return g_best_lap;
}

typedef struct Field {
    RaceStanding s;
    AiScore sc;  /* timing sector, lap-open mark, lap distance cut on the line, scoring distance, grid slot */
    float speed;
    int key;     /* 0 the player, 1 + the AI index */
} Field;

/* The order (spec_classement 2, sub_486E90 as a landmark): the field is sorted every 0.25 s (every frame while a caution
   is pending); between two sorts the places hold, and each car's previous place breaks the ties. One rank per row (the
   field's cars, GAME_FIELD_MAX); a car not ranked yet comes after every ranked one, by its row. */
static int g_rank[GAME_FIELD_MAX];
static float g_rank_at = -1.0f;
static int g_rank_n, g_rank_session = -1;

static int rank_of(const Field *f) {
    return g_rank[f->key] > 0 ? g_rank[f->key] : GAME_FIELD_MAX + f->key;
}

static int prev_cmp(const void *a, const void *b) {
    return rank_of(a) - rank_of(b);
}

/* A race before the green: the grid (sub_482B80). */
static int grid_cmp(const void *a, const void *b) {
    const Field *fa = a, *fb = b;
    int ga = fa->sc.grid > 0 ? fa->sc.grid : GAME_SLOTS, gb = fb->sc.grid > 0 ? fb->sc.grid : GAME_SLOTS;
    return ga != gb ? ga - gb : prev_cmp(a, b);
}

/* A race from the green (sub_482BC0): disqualified cars last; more laps first; on as many laps, a car that took the flag
   behind one that did not, two that did by their race time; on lap 0, a car whose lap is not open yet (nor sector 1
   nor the line since the lights or the green) behind; then the higher timing sector, the longer scoring distance, the
   previous place. A retired car is placed by its laps and the distance it had: only a disqualification sends a car to
   the back. Before 12 November (night) the order took laps and the distance of the nearest waypoint, without the timing
   sector: a car still on a slot before the line was near L, first on lap 0; and retired cars went after the others. */
static int race_cmp(const void *a, const void *b) {
    const Field *fa = a, *fb = b;
    if (fa->s.status == 3 || fb->s.status == 3) return fa->s.status != fb->s.status ? (fa->s.status == 3 ? 1 : -1) : prev_cmp(a, b);
    if (fa->s.laps != fb->s.laps) return fb->s.laps - fa->s.laps;
    if (fa->s.status == 1 || fb->s.status == 1) {
        if (fa->s.status != fb->s.status) return fa->s.status == 1 ? 1 : -1;
        if (fa->s.finish_t != fb->s.finish_t) return fa->s.finish_t < fb->s.finish_t ? -1 : 1;
        return prev_cmp(a, b);
    }
    if (fa->s.laps == 0 && (fa->sc.mark != 0) != (fb->sc.mark != 0)) return fa->sc.mark ? -1 : 1;
    if (fa->sc.tsec != fb->sc.tsec) return fb->sc.tsec - fa->sc.tsec;
    if (fa->sc.hold != fb->sc.hold) return fa->sc.hold > fb->sc.hold ? -1 : 1;
    return prev_cmp(a, b);
}

/* Other sessions (sub_482A10): disqualified last, a car with a time before one without, the best lap, the previous
   place. */
static int other_cmp(const void *a, const void *b) {
    const Field *fa = a, *fb = b;
    int ta = fa->s.best > 0, tb = fb->s.best > 0;
    if (fa->s.status == 3 || fb->s.status == 3) return fa->s.status != fb->s.status ? (fa->s.status == 3 ? 1 : -1) : prev_cmp(a, b);
    if (ta != tb) return ta ? -1 : 1;
    if (ta && fa->s.best != fb->s.best) return fa->s.best < fb->s.best ? -1 : 1;
    return prev_cmp(a, b);
}

/* Where a car is in the race, for the gaps: laps x L + the lap distance cut on the line, a car on lap 0 whose lap is not
   open yet counting as lap -1 (sub_4B8A60). */
static float race_x(const Field *f, float L) {
    int laps = f->s.laps == 0 && f->sc.mark == 0 ? -1 : f->s.laps;
    return (float)laps * L + f->sc.dist;
}

int race_field_n(void) {
    return 1 + ai_count();
}

/* The server's standings on a client (race_net_order): the cars' ids in its order (-1 the player, else the AI index). */
static int g_norder[GAME_SLOTS], g_norder_n;

static void net_order_apply(Field *field, int n) {
    Field tmp[n > 0 ? n : 1];
    unsigned char used[n > 0 ? n : 1];
    int m = 0, k, i;
    memset(used, 0, sizeof(used));
    for (k = 0; k < g_norder_n; k++) {
        for (i = 0; i < n; i++) {
            if (used[i] || field[i].s.ai != g_norder[k]) continue;
            used[i] = 1;
            tmp[m++] = field[i];
            break;
        }
    }
    for (i = 0; i < n; i++) {
        if (!used[i]) tmp[m++] = field[i];
    }
    memcpy(field, tmp, sizeof(Field) * (size_t)n);
}

void race_net_order(const int *id, int n) {
    int k;
    g_norder_n = 0;
    for (k = 0; id && k < n && k < GAME_SLOTS; k++) g_norder[g_norder_n++] = id[k];
    g_rank_at = -1.0f;
}

int race_standings(RaceStanding *out, int cap) {
    Field field[race_field_n()];
    /* Without the local player's car: the kiosk; a multiplayer client without a car of its own (a spectator, a
       passenger: no slot, spec_multijoueur 6.1, so no vehicle of its own in the standings). Until 1 December 2026
       the port listed a spectator's chosen car in its own monitor, last with no lap. */
    int none = g_no_player || (g_net_mode && net_spectating());
    int n = 0, i, race = race_session_is_race();
    float L = track_lap_length();
    if (!g_active || !out || cap < 1) return 0;
    if (g_rank_session != g_session || g_clock < g_rank_at) {
        memset(g_rank, 0, sizeof(g_rank));
        g_rank_session = g_session;
        g_rank_at = -1.0f;
        memset(&g_pl_score, 0, sizeof(g_pl_score));
    }
    memset(&field[0], 0, sizeof(field[0]));
    apps_driver(field[0].s.name, sizeof(field[0].s.name), field[0].s.team, sizeof(field[0].s.team), field[0].s.cls, sizeof(field[0].s.cls));
    field[0].s.laps = g_lap;
    field[0].s.best = g_best_lap;
    field[0].s.player = 1;
    field[0].s.ai = -1;
    field[0].s.status = race ? g_finish_status : 0;
    field[0].s.finish_t = race ? g_finish_t : 0;
    field[0].s.dnf_why = race ? g_dnf_why : 0;
    if (field[0].s.status != 2) player_score(&g_pl_score);
    field[0].sc = g_pl_score;
    field[0].sc.grid = g_weekend.grid_slot + 1;
    field[0].speed = g_driving ? phys_speed() : 0;
    /* Without the local player's car the field is the AI's alone; the cars keep their keys. */
    n = none ? 0 : 1;
    for (i = 0; i < ai_count() && n < (int)(sizeof(field) / sizeof(field[0])); i++) {
        Field *f = &field[n];
        if (!ai_present(i)) continue;
        memset(f, 0, sizeof(*f));
        ai_driver(i, f->s.name, sizeof(f->s.name), f->s.team, sizeof(f->s.team), f->s.cls, sizeof(f->s.cls));
        ai_timing(i, &f->s.laps, &f->s.best, 0, &f->speed);
        ai_score(i, &f->sc);
        f->s.ai = i;
        f->key = none ? n + 1 : n;
        f->s.status = race ? ai_finish_status(i) : 0;
        if (race) ai_result(i, &f->s.finish_t, &f->s.dnf_why);
        n++;
    }
    if (g_rank_at < 0 || n != g_rank_n || CLK24(g_clock - g_rank_at) >= 0.25f || (race && g_yel == YEL_PENDING)) {
        /* A race whose end was simulated before the green is classified as a race too (the session in phase 8,
           spec_championnat 13 No. 7). */
        qsort(field, (size_t)n, sizeof(field[0]), !race ? other_cmp : g_green || g_sim_done ? race_cmp : grid_cmp);
        /* A multiplayer client: the server's standings (its class 3 subtype 5: each car takes its place), the cars it
           has not placed after them in this machine's order. */
        if (g_net_mode == 2 && g_norder_n > 0) net_order_apply(field, n);
        for (i = 0; i < n; i++) g_rank[field[i].key] = i + 1;
        g_rank_at = g_clock;
        g_rank_n = n;
    } else {
        qsort(field, (size_t)n, sizeof(field[0]), prev_cmp);
    }
    /* Gaps to the leader (the monitor's GAP column, spec_commissaire 2.2): laps down, else the time behind, which on
       the same lap adds up the gaps car to car (distance between them over the speed of the one behind); once both
       have the flag, the difference of their race times. */
    for (i = 0; i < n; i++) {
        field[i].s.laps_down = i == 0 ? 0 : field[0].s.laps - field[i].s.laps;
        if (field[i].s.laps_down < 0) field[i].s.laps_down = 0;
        if (i == 0) {
            field[i].s.gap = 0;
        } else if (field[i].s.status == 1 && field[0].s.status == 1) {
            field[i].s.gap = sim_fmaxf(0, field[i].s.finish_t - field[0].s.finish_t);
        } else if (field[i].s.laps_down == 0) {
            float ds = race_x(&field[i - 1], L) - race_x(&field[i], L);
            float sp = field[i].speed > 8.0f ? field[i].speed : 8.0f;
            if (ds < 0) ds = 0;
            field[i].s.gap = field[i - 1].s.gap + ds / sp;
        } else {
            field[i].s.gap = 0;
        }
        if (i < cap) out[i] = field[i].s;
    }
    return n < cap ? n : cap;
}

int race_laps_total(void) {
    return g_active && race_session_is_race() ? laps_total() : 0;
}

/* The session's lap limit (dword_9D4B20): the race's laps with those the cautions added, a session's <Session>Laps
   (12 in a qualifying without the key); 0 none. */
int race_lap_limit(void) {
    if (!g_active || !g_session_count) return 0;
    return race_session_is_race() ? laps_total() : session()->laps;
}

/* ---------- Results, the simulated end of a session, restarts, leaving the car ----------
   spec_menus_seance_options 2.6, 2.9 and 3. Nothing here runs per frame: the simulation and the files are made at the
   button or the key that asks for them. */

/* A number of an ini-style file ("Key="value" // comment"), fallback when absent. */
static int ini_int(const char *path, const char *key, int fallback) {
    uint8_t *text = 0;
    size_t size = 0, kl = strlen(key);
    const char *p;
    int v = fallback;
    if (!read_file(path, &text, &size) || !text) return fallback;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (p = (const char *)text; p && *p;) {
        const char *e = strchr(p, '\n');
        while (*p == ' ' || *p == '\t') p++;
        if (strncasecmp(p, key, kl) == 0) {
            const char *q = p + kl;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '=') {
                q++;
                while (*q == ' ' || *q == '"') q++;
                v = atoi(q);
                break;
            }
        }
        p = e ? e + 1 : 0;
    }
    free(text);
    return v;
}

/* The weekend's header (sub_4871F0 as a landmark, spec 3.3): the setting, the profile, the rFm, the GDB's names, the
   AIW lap, the race's laps and minutes, the rules of the mode, the opponents' filter, the connection of
   Multiplayer.ini; the PLR's Multi-session Results, Number Race Results and Disconnected Results. */
static void results_open(void) {
    ResultsWeekend w;
    const Rfm *rfm = g_weekend.rfm;
    char player[48], team[32], cls[16], venue[96], course[96], event[96], dir[PATH_CAP], path[PATH_CAP];
    float free_settings;
    memset(&w, 0, sizeof(w));
    apps_driver(player, sizeof(player), team, sizeof(team), cls, sizeof(cls));
    if (!track_gdb_text("VenueName", venue, sizeof(venue))) venue[0] = 0;
    if (!track_gdb_text("TrackName", course, sizeof(course))) course[0] = 0;
    if (!track_gdb_text("EventName", event, sizeof(event))) event[0] = 0;
    w.root = apps_root();
    {
        /* The game mode (Settings Type, dword_755B88; sub_4871F0): 1 "Practice", 2 "Quick Race" (the kiosk's), 3 "Race
           Weekend", 4 "Season", 5 "Multiplayer", else "Unknown" (spec_petits_systemes 9; before, a championship wrote
           "Championship", M). */
        static const char *const names[6] = {"Unknown", "Practice", "Quick Race", "Race Weekend", "Season", "Multiplayer"};
        int mode = apps_get_game_mode();
        w.setting = names[mode >= 1 && mode <= 5 ? mode : 0];
    }
    w.player_file = player;
    w.mod = rfm ? rfm->file : "";
    w.season = "";
    w.venue = venue;
    w.course = course;
    w.event = event;
    w.track_length = track_lap_length();
    w.race_laps = g_weekend.race_laps;
    w.race_time = g_weekend.race_minutes;
    w.mech_fail_rate = (int)settings_value("Failure Rate", 1);
    w.damage_mult = (int)settings_value("Damage Multiplier", 50);
    w.fuel_mult = settings_value("Fuel Consumption Multiplier", 1);
    w.tire_mult = settings_value("Tire Wear Multiplier", 1);
    w.vehicles_allowed = apps_opponent_filter();
    w.parc_ferme = (int)settings_value("ParcFerme", 3);
    w.fixed_setups = (int)settings_value("Fixed Setups", 0);
    /* FreeSettings -1: the GDB's or the rFm's; -1 there too gives 11, the value of the player's files. */
    free_settings = settings_value("FreeSettings", -1);
    if (free_settings < 0) free_settings = scoring("FreeSettings", -1);
    w.free_settings = free_settings < 0 ? 11 : (int)free_settings;
    w.fixed_upgrades = (int)settings_value("Fixed Upgrades", 0);
    w.conn_type = 2;
    w.conn_up = w.conn_down = 64;
    snprintf(dir, sizeof(dir), "%s/UserData", plat_own_root(apps_root()));
    if (find_ci(dir, player, path, sizeof(path))) {
        char file[PATH_CAP];
        str_copy(dir, sizeof(dir), path);
        if (find_ci(dir, "Multiplayer.ini", file, sizeof(file))) {
            w.conn_type = ini_int(file, "Net Connection Type", 2);
            w.conn_up = ini_int(file, "Upstream Rated KBPS", 64);
            w.conn_down = ini_int(file, "Downstream Rated KBPS", 64);
        }
    }
    w.multi_session = settings_value("Multi-session Results", 0) > 0.5f;
    w.keep = (int)settings_value("Number Race Results", 10);
    w.disconnected = settings_value("Disconnected Results", 1) > 0.5f;
    results_weekend_open(&w);
}

/* The cars of the session in the results: the player (slot 0) and each AI car by its vehicle slot. A car already listed
   keeps its laps. */
static void results_field(void) {
    char name[48], team[32], cls[16];
    unsigned char code[8];
    int i;
    if (g_rp_replay_mode) return;
    /* A multiplayer client without a slot (a spectator, a passenger) has no car in the session. */
    if (!g_no_player && !(g_net_mode && net_spectating())) {
        apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        results_car(0, name, g_veh_path, 1);
        results_drivers(0, (const char (*)[64])g_driver_name, g_driver_n, g_driver_cur);
        if (phys_def_upgrade_code(0, code)) results_car_code(0, code);
    }
    for (i = 0; i < ai_count(); i++) {
        AiDash d;
        if (!ai_present(i)) continue;
        ai_driver(i, name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        results_car(ai_slot(i), name, ai_dash(i, &d) ? d.veh_file : "", 0);
        if (ai_upgrade_code(i, code)) results_car_code(ai_slot(i), code);
    }
}

/* ControlAndAids of the player (spec 3.3): "PlayerControl", then each aid in use (its effective level). */
static void player_aids(char *out, size_t cap) {
    static const struct {
        int aid;
        const char *name;
        int level;
    } k[] = {{PHYS_AID_TC, "TC", 1},           {PHYS_AID_ABS, "ABS", 1},          {PHYS_AID_STABILITY, "Stability", 1},
             {PHYS_AID_SHIFT, "AutoShift", 1}, {PHYS_AID_STEERING, "Steering", 1}, {PHYS_AID_BRAKING, "Braking", 1},
             {PHYS_AID_CLUTCH, "Clutch", 0},   {PHYS_AID_INVULNERABLE, "Invulnerable", 0}, {PHYS_AID_OPPOSITE, "Opposite", 0},
             {PHYS_AID_SPIN, "SpinRecovery", 0}, {PHYS_AID_AUTOPIT, "AutoPit", 0}, {PHYS_AID_LIFT, "AutoLift", 0},
             {PHYS_AID_BLIP, "AutoBlip", 0}};
    size_t i, n;
    str_copy(out, cap, "PlayerControl");
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        int lv = phys_aid_level(k[i].aid);
        if (lv <= 0) continue;
        n = strlen(out);
        if (n + 2 >= cap) break;
        if (k[i].level) snprintf(out + n, cap - n, ",%s=%d", k[i].name, lv);
        else snprintf(out + n, cap - n, ",%s", k[i].name);
    }
}

/* The session ends (sub_463490 as a landmark): the results' block is closed in the session's order, then written
   (results.c), and the replay is closed by the next start_session. */
static void session_close(void) {
    RaceStanding st[race_field_n()];
    ResultsDriver d[race_field_n()];
    int n, i, k, m = 0, race = race_session_is_race();
    if (!g_active || g_rp_replay_mode || !g_session_count) return;
    g_rank_at = -1.0f;
    n = race_standings(st, race_field_n());
    for (i = 0; i < n; i++) {
        ResultsDriver *r = &d[m++];
        memset(r, 0, sizeof(*r));
        r->slot = st[i].ai < 0 ? 0 : ai_slot(st[i].ai);
        r->position = i + 1;
        r->class_position = 1;
        for (k = 0; k < i; k++) {
            if (strcasecmp(st[k].cls, st[i].cls) == 0) r->class_position++;
        }
        r->laps = st[i].laps;
        r->best = st[i].best;
        if (race) {
            AiScore sc;
            r->status = st[i].status;
            r->dnf_why = st[i].dnf_why;
            r->finish_t = st[i].finish_t;
            r->grid = st[i].ai < 0 ? g_weekend.grid_slot + 1 : (ai_score(st[i].ai, &sc) ? sc.grid : 0);
        } else if (st[i].ai >= 0) {
            /* Outside a race (spec_seances 9): "Finished Normally" for a car finished at the lap limit or the end, "DQ";
               no DNF. */
            r->status = ai_finish_status(st[i].ai) == 3 ? 3 : ai_session_done(st[i].ai) ? 1 : 0;
        } else {
            r->status = g_finish_status == 1 || g_finish_status == 3 ? g_finish_status : 0;
        }
        if (st[i].ai < 0) player_aids(r->aids, sizeof(r->aids));
        else str_copy(r->aids, sizeof(r->aids), "AIControl");
    }
    {
        /* <Points> and <ClassPoints> (sub_48C600): the points of the car with its place, then with its class place
           (spec_championnat 3.5, 13 No. 8). */
        SeasonCar cars[race_field_n() + 1];
        int ai_of[race_field_n() + 1], nc = race_season_cars(cars, ai_of, race_field_n() + 1), c;
        for (i = 0; i < m && i < n; i++) {
            for (c = 0; c < nc && ai_of[c] != st[i].ai; c++) {
            }
            d[i].points = c < nc ? season_points(cars, nc, c, session()->kind, 0) : 0;
            d[i].class_points = c < nc ? season_points(cars, nc, c, session()->kind, 1) : 0;
        }
    }
    if (race) {
        /* The place on the grid among the cars of the same class. */
        for (i = 0; i < m && i < n; i++) {
            d[i].class_grid = d[i].grid > 0 ? 1 : 0;
            for (k = 0; k < m && k < n; k++) {
                if (k != i && d[k].grid > 0 && d[i].grid > 0 && d[k].grid < d[i].grid && strcasecmp(st[k].cls, st[i].cls) == 0) d[i].class_grid++;
            }
        }
    }
    /* The cars that left the session (Boot) follow, from the results' own list (results.c). */
    results_session_close(d, m, g_clock);
    /* The career's track records and TotalLaps (sub_474690): the player's laps and best lap of the session. */
    if (g_close_hook && !g_no_player) g_close_hook(session()->kind, g_lap, g_best_lap);
}

/* The race grid from the qualifying (the order of its results): the player's slot and every AI entry's, kept for the
   weekend's race. A car without a time is behind those with one (the player in a championship without one starts
   last). */
static void grid_from_qualifying(void) {
    RaceStanding st[race_field_n()];
    int slots = 1 + ai_entries(), map[slots], n, i;
    for (i = 0; i < slots; i++) map[i] = -1;
    g_rank_at = -1.0f;
    n = race_standings(st, race_field_n());
    for (i = 0; i < n; i++) {
        int slot = st[i].ai < 0 ? 0 : ai_slot(st[i].ai);
        if (slot >= 0 && slot < slots) map[slot] = i;
        if (st[i].ai < 0) g_weekend.grid_slot = i;
    }
    ai_set_grid(map, slots);
}

/* A simulated lap's time (sub_46CA10, spec_seances 12): the base lap b (1.05 x the vehicle profile's lap, sub_428730)
   and the talent Speed S: x = (rand % 40) x 0.01 - 0.01 + 1 - S held to [0, 1], p = x^1.334, r = (rand % 50) x 0.01 +
   0.5 at most 1; b + 0.25 b r p - 0.25. The two draws are the game's rand (gamerand.h). The keys Qualify Laptime and
   Race Laptime of the GDBs are read by nothing in 1.255 (their names' pointers have no reader). */
static float sim_lap_time(float base, float speed) {
    float x = (float)(game_rand() % 40) * 0.01f - 0.01f + 1.0f - speed, p, r;
    if (x > 1.0f) x = 1.0f;
    if (x < 0) x = 0;
    p = sim_powf(x, 1.334f);
    r = (float)(game_rand() % 50) * 0.01f + 0.5f;
    if (r > 1.0f) r = 1.0f;
    return base * 0.25f * (r * p) - 0.25f + base;
}

/* The retirement of a simulated lap (sub_470650): in a race only. A wheel gone is an accident (1) and the mechanical
   state 2 a failure (2); Failure Rate 3 nothing more; else an accident when u <= Crash x 0.01 / limit (the damage is
   always on, sub_46C9E0's first argument), then, failures on, a failure when u <= (1 - 0.01 x CompletedLaps) / limit x k;
   limit the session's lap limit (dword_9D4B20, 2^31 - 1 without one), u the shared table's next value (particles_u,
   dword_B23C50). Returns 0, 1 or 2. */
static int sim_retire(const AiSim *a, int race, float limit, int failures, float k, int rate) {
    int r = 0;
    if (!race) return 0;
    if (a->wheels_off > 0) return 1;
    if (a->mech == 2) return 2;
    if (rate == 3) return 0;
    if (particles_u() <= a->crash * 0.01f / limit) r = 1;
    if (!failures || r == 1) return r;
    return particles_u() <= (1.0f - 0.01f * a->done_laps) / limit * k ? 2 : r;
}

/* The reason of a simulated retirement (sub_471630): 6 the accident; for a failure the shared table's next u: under
   0.3 engine (1), 0.45 gearbox (2), 0.6 clutch (3), 0.75 suspension (4), 0.89 brakes (5), 0.91 (7), 0.93 electronics
   (8), 0.96 fuel (9), else none (0). */
static int sim_reason(int r) {
    float u;
    if (r == 1) return 6;
    u = particles_u();
    return u < 0.3f ? 1 : u < 0.45f ? 2 : u < 0.6f ? 3 : u < 0.75f ? 4 : u < 0.89f ? 5 : u < 0.91f ? 7 : u < 0.93f ? 8 : u < 0.96f ? 9 : 0;
}

/* FINISH SESSION (sub_4C1AE0, sub_4C0F30, sub_470760, sub_471630, sub_46CC50; spec_seances 12, spec_championnat 13
   No. 7): every AI car goes back to its garage, then the rest of the session is run by steps of 45 s of the session's
   clock. Each AI car still racing - laps under the limit, outside a race also laps + 2 under it and, outside the
   qualifying, laps no more than its current planned stop - adds the step to its time on its lap (from 0: a lap begun
   is begun again); its lap's time is drawn when it has none (sim_lap_time); once its time passes it, the lap either
   retires it (sim_retire, sim_reason) or counts - 1 lap in a race, 3 outside (out, timed, in) - with its time, its best
   and the overshoot carried on; it finishes at the lap limit, or in a race once a car had finished at the step's start
   (that step ends the race). The run stops at the step that finds the session's length (end - start) under the clock
   (compared as such), when nobody lapped, or after the race's first flag. Then every car with a lap drawn finishes that
   lap (one lap, its time to the clock) and every car still at status 0, the player's included, is finished; outside a
   race the clock goes to the end + 1 s. The player's car is never simulated. */
void race_finish_session(void) {
    const Session *s;
    int n = ai_count(), cars = n > 0 ? n : 1, i, race, place[cars], touched[cars], rate, failures, guard, go = 1;
    float k = 0, limit, tlim, sim, start, base[cars], lap[cars], acc[cars];
    AiSim a[cars];
    RaceStanding st[race_field_n()];
    if (!g_active || g_rp_replay_mode || !g_session_count || g_sim_done) return;
    s = session();
    race = s->kind == SES_RACE;
    /* Failure Rate (dword_752F88): 1 a failure factor of 1, in a race 1 / s; 2 a factor of 1; 0 and 3 no failures. */
    rate = (int)settings_value("Failure Rate", 2);
    failures = rate == 1 || rate == 2;
    k = rate == 2 ? 1.0f : rate == 1 ? (race ? 1.0f / failure_scale() : 1.0f) : 0;
    if (!(k > 0)) failures = 0;
    limit = race ? (float)(laps_total() > 0 ? laps_total() : 0x7FFFFFFF) : (float)(s->laps > 0 ? s->laps : 0x7FFFFFFF);
    /* The session's start (flt_9D4B24) and its length end - start, compared with the clock as such (sub_471630). A race
       left before its green has no end yet in the game (its loop would only stop at a flag); the port starts its time
       at the simulation then (port's reading). */
    start = race ? (g_green ? g_green_time : g_clock) : GREEN_DELAY;
    tlim = s->seconds > 0 ? (race && !g_green ? g_clock + s->seconds : s->seconds) : 3.4e38f;
    sim = g_clock;
    for (i = 0; i < cars; i++) place[i] = touched[i] = 0;
    g_rank_at = -1.0f;
    {
        int m = race_standings(st, race_field_n()), r;
        for (r = 0; r < m; r++) {
            if (st[r].ai >= 0 && st[r].ai < n) place[st[r].ai] = r + 1;
        }
    }
    for (i = 0; i < n; i++) {
        lap[i] = -1.0f;
        acc[i] = 0;
        base[i] = 0;
        /* A remote car (multiplayer) is its own machine's: never simulated here. */
        if (!ai_present(i) || ai_remote(i) || !ai_sim_get(i, &a[i])) continue;
        touched[i] = 1;
        base[i] = a[i].base;
    }
    for (guard = 0; go && guard < 100000; guard++) {
        int over = 0, any = 0;
        if (tlim > 0 && tlim <= sim) {
            go = 0;
            break;
        }
        if (race) {
            for (i = 0; i < n; i++) over |= touched[i] && a[i].status == 1;
            over |= g_finish_status == 1;
        }
        sim += 45.0f;
        for (i = 0; i < n; i++) {
            int r;
            float carry;
            acc[i] += 45.0f;
            if (!touched[i] || a[i].status != 0 || !(base[i] > 0) || !((float)a[i].laps < limit)) continue;
            if (!race && !((float)(a[i].laps + 2) < limit && (s->kind == SES_QUALIFY || a[i].laps <= a[i].plan_lap))) continue;
            any = 1;
            if (lap[i] < 0) lap[i] = sim_lap_time(base[i], a[i].skill);
            if (!(acc[i] > lap[i])) continue;
            r = sim_retire(&a[i], race, limit, failures, k, rate);
            if (r) {
                a[i].status = 2;
                a[i].dnf_why = sim_reason(r);
            } else {
                carry = acc[i] - lap[i];
                a[i].laps += race ? 1 : 3;
                a[i].last = lap[i];
                if (!(a[i].best > 0) || lap[i] < a[i].best) a[i].best = lap[i];
                results_cross(ai_slot(i), 0, sim - carry, sim - carry, lap[i], a[i].fuel, place[i]);
                if ((float)a[i].laps >= limit || over) {
                    a[i].status = 1;
                    a[i].finish_t = sim - start - carry;
                    if (race) go = 0;
                }
                acc[i] -= lap[i];
            }
            lap[i] = -1.0f;
        }
        g_clock += 45.0f;
        if (!any) go = 0;
    }
    /* sub_46CC50: a lap drawn is finished, then every car still racing is finished. */
    for (i = 0; i < n; i++) {
        if (!touched[i] || a[i].status == 2 || a[i].status == 3) continue;
        if (lap[i] > 0) {
            a[i].laps++;
            a[i].status = 1;
            a[i].finish_t = sim + (lap[i] - acc[i]) - start;
        }
        if (a[i].status == 0) a[i].status = 1;
    }
    for (i = 0; i < n; i++) {
        if (touched[i]) ai_sim_set(i, &a[i]);
    }
    if (g_finish_status == 0) {
        g_finish_status = 1;
        g_finish_t = race && g_green ? g_clock - g_green_time : 0;
    }
    if (!race && s->seconds > 0) g_clock = GREEN_DELAY + s->seconds + 1.0f;
    if (race) g_checkered = 1;
    g_over = 1;
    g_sim_done = 1;
    g_rank_at = -1.0f;
}

/* NEXT SESSION (sub_4D8AC0, spec_menus_seance_options 2.6): a qualifying session is first run to its end (the grid
   needs times) and gives the race grid; the session is closed (results) and the next one ticked begins (the sessions
   not ticked are not in the weekend). */
int race_next_session(void) {
    if (!g_active || g_session + 1 >= g_session_count) {
        return 0;
    }
    if (session()->kind == SES_QUALIFY) {
        /* The end of the qualifying is simulated only with Run Qualify (sub_4D8AC0, spec_championnat 13 No. 5); its
           standings give the grid either way. Never in multiplayer: a server's next session goes straight to the
           session's change (sub_4C21D0 -> sub_529880 -> sub_4647E0, spec_multijoueur 8.6), on the host as on every
           client, so that a car still running keeps its status on every machine (until 1 December 2026 the host
           simulated it, and its cars were "Finished Normally" there and "None" on the clients). */
        if (!g_sim_done && g_weekend.run[4] && g_net_mode == 0) race_finish_session();
        grid_from_qualifying();
    }
    if (g_next_hook) g_next_hook(session()->kind, g_sessions[g_session + 1].kind);
    session_close();
    g_driving = 0;
    start_session(g_session + 1);
    return 1;
}

void race_set_next_hook(void (*fn)(int from_kind, int to_kind)) {
    g_next_hook = fn;
}

void race_set_career_hooks(void (*start)(int kind, int grid), void (*close)(int kind, int laps, float best), void (*restart)(void)) {
    g_start_hook = start;
    g_close_hook = close;
    g_restart_hook = restart;
}

float race_weekend_distance(void) {
    return g_weekend_m;
}

float race_drive_share(void) {
    float t = g_drive_own + g_drive_other;
    return t > 0 ? g_drive_own / t : -1.0f;
}

int race_take_timed_laps(float *T, int *count, int cap) {
    int i, n = g_timed_n < cap ? g_timed_n : cap;
    for (i = 0; i < n; i++) {
        T[i] = g_timed_T[i];
        count[i] = g_timed_k[i];
    }
    g_timed_n = 0;
    g_timed_laps = 0;
    return n;
}

int race_session_kind(void) {
    if (!g_active || !g_session_count) return 0;
    return session()->kind;
}

int race_season_cars(SeasonCar *cars, int *ai_of_car, int cap) {
    RaceStanding st[race_field_n()];
    int n, i, k, m = 0, champ = settings_is_champ();
    if (!g_active || !g_session_count) return 0;
    g_rank_at = -1.0f;
    n = race_standings(st, race_field_n());
    /* The order of the vehicle slots: the player is slot 0, or slot N after the AI entries in a championship. */
    for (k = -1; k <= ai_count(); k++) {
        int want = champ ? (k == ai_count() ? -1 : k) : k;
        if (champ && k == -1) continue;
        for (i = 0; i < n && m < cap; i++) {
            SeasonCar *c;
            const ResultsLap *laps = 0;
            int j, count;
            if (st[i].ai != want) continue;
            c = &cars[m];
            memset(c, 0, sizeof(*c));
            c->place = i + 1;
            c->class_place = 1;
            for (j = 0; j < i; j++) {
                if (strcasecmp(st[j].cls, st[i].cls) == 0) c->class_place++;
            }
            c->laps = st[i].laps;
            c->status = st[i].status;
            c->best = st[i].best;
            c->power = ai_power_weight(st[i].ai);
            str_copy(c->cls, sizeof(c->cls), st[i].cls);
            /* Laps led: the laps completed with the first place at the line (sub_46A5C0). */
            count = results_laps(st[i].ai < 0 ? 0 : ai_slot(st[i].ai), &laps);
            for (j = 0; laps && j < count && j < st[i].laps; j++) c->laps_led += laps[j].place == 1;
            if (ai_of_car) ai_of_car[m] = st[i].ai;
            m++;
        }
    }
    return m;
}

int race_mid_session(void) {
    const Session *s;
    RaceStanding st[race_field_n()];
    int n, i, limit, half;
    if (!g_active || !g_session_count) return 0;
    if (g_sim_done || g_over) return 1;
    s = session();
    if (s->kind == SES_RACE) {
        if (g_green && s->seconds > 0 && CLK24(g_clock - g_green_time) >= s->seconds * 0.5f) return 1;
        limit = laps_total();
    } else {
        if (s->seconds > 0 && g_clock >= GREEN_DELAY + s->seconds) return 1;
        limit = s->laps;
    }
    /* (limit + 1) >> 1 laps at the line; without a limit, the first crossing. */
    half = limit > 0 ? (limit + 1) >> 1 : 0;
    g_rank_at = -1.0f;
    n = race_standings(st, race_field_n());
    for (i = 0; i < n; i++) {
        const ResultsLap *laps = 0;
        if (half > 0 ? st[i].laps >= half : results_laps(st[i].ai < 0 ? 0 : ai_slot(st[i].ai), &laps) > 0) return 1;
    }
    return 0;
}

void race_leave_simulate(void) {
    RaceStanding st[race_field_n()];
    int n, i, running = 0;
    if (!g_active || g_rp_replay_mode || !g_session_count || !race_session_is_race()) return;
    g_rank_at = -1.0f;
    n = race_standings(st, race_field_n());
    for (i = 0; i < n; i++) running |= st[i].status == 0;
    if (!running) return;
    if (!g_sim_done) race_finish_session();
    /* The game marks every car still at status 0 finished, the player's with its real laps (sub_46CC50). */
    if (g_finish_status == 0) {
        g_finish_status = 1;
        g_finish_t = g_green ? g_clock - g_green_time : 0;
    }
    g_rank_at = -1.0f;
}

/* Restart Race (sub_4C21D0 with 7): the session is closed (results, replay) and the race starts again, the field in its
   garages and the grid at the next drive. */
static void restart_race(void) {
    if (!g_active || !race_session_is_race()) return;
    /* The career pays the race left when it was half done (spec_carriere 2.11), before the session closes. */
    if (g_restart_hook && !g_rp_replay_mode && !g_no_player) g_restart_hook();
    /* A new session: results, models, pit boxes, the track's session (simthread.h). */
    sim_exclusive("restart");
    session_close();
    g_next_how = 1;
    if (g_driving) {
        g_driving = 0;
        g_eye_valid = 0;
        g_view_valid = 0;
        sound_car_mode(SOUND_CAR_MONITOR);
    }
    g_exit_menu = 0;
    start_session(g_session);
}

void race_restart_race(void) {
    snprintf(g_restart_note, sizeof(g_restart_note), "monitor button at %.1f s", g_clock);
    restart_race();
}

/* Restart Weekend (sub_4C2260 with 1): the session is closed and the weekend starts again at its first session, the
   grid of the setup back. */
void race_restart_weekend(void) {
    if (!g_active || g_weekend.test_day || g_rp_replay_mode) return;
    session_close();
    g_driving = 0;
    g_next_how = 2;
    ai_set_grid(0, 0);
    g_weekend.grid_slot = g_grid_slot0;
    start_session(0);
}

/* The monitor's buttons (spec_menus_seance_options 2.6), without the rules of the game mode (apps.c). */
int race_can_drive(void) {
    const Session *s;
    if (!g_active || g_rp_replay_mode || !g_session_count || g_sim_done || g_no_player) return 0;
    /* A multiplayer client without a slot (none given yet, "Not Ready In Time For Race", a spectator) has no car in the
       server's session (spec_multijoueur 8.3). */
    if (g_net_mode == 2 && net_own_slot() < 0) return 0;
    /* (a player's server whose host gave his car at a hot swap: he rides it until it comes back to him) */
    if (g_net_mode && net_spectating()) return 0;
    s = session();
    if (g_finish_status == 3) return 0;
    if (s->kind == SES_RACE) return g_finish_status == 0;
    /* The qualifying's allowance hides RACE from laps - 1 only without No AI Control (spec_seances 5). */
    if (s->kind == SES_QUALIFY && s->laps > 0 && g_lap >= s->laps - 1 && settings_value("No AI Control", 1) < 0.5f) return 0;
    if (s->seconds > 0 && g_clock >= GREEN_DELAY + s->seconds) return 0;
    return 1;
}

int race_can_finish(void) {
    const Session *s;
    int i;
    if (!g_active || g_rp_replay_mode || !g_session_count || g_sim_done) return 0;
    s = session();
    if (s->kind == SES_RACE) {
        if (g_finish_status == 0) return 0;
        if (s->seconds > 0 && g_green && g_clock >= g_green_time + s->seconds) return 0;
        for (i = 0; i < ai_count(); i++) {
            if (ai_present(i) && ai_finish_status(i) == 0) return 1;
        }
        return 0;
    }
    return s->kind != SES_TEST && s->seconds > 0 && g_clock < GREEN_DELAY + s->seconds;
}

int race_can_next(void) {
    int kind;
    if (!g_active || g_rp_replay_mode || !g_session_count || g_session + 1 >= g_session_count) return 0;
    kind = session()->kind;
    return kind >= SES_P1 && kind <= SES_WARMUP;
}

int race_test_day(void) {
    return g_active && g_session_count && session()->kind == SES_TEST;
}

/* Add AI (sub_4D8E70) and Boot (sub_4D8BF0): the field of the session changes; the results list the new car, the car
   booted is listed as disconnected; a booted car watched gives the camera back to the first car (the player's). */
int race_add_ai(void) {
    int i;
    if (!g_active || g_rp_replay_mode) return -1;
    i = ai_add();
    if (i >= 0) {
        if (i < RP_CARS) g_ai_mass[i] = 0;
        results_field();
        pitboxes_update();
    }
    return i;
}

int race_can_add_ai(void) {
    /* The game's test (sub_4C2150, its bound from sub_4C2170; spec_nombre_adversaires 2.4): outside a race, the
       vehicles of the session, the player's included (a booted car has left the list), under min(Max Opponents + 1,
       104), Max Opponents 19 without the key; and the session's tables (the console's ~Max Opponents). */
    int bound = rfm_max_opponents(apps_rfm(), 0) + 1, cars = 1 + ai_present_count();
    if (bound > GAME_FIELD_MAX) bound = GAME_FIELD_MAX;
    return g_active && !g_rp_replay_mode && !race_session_is_race() && cars < bound && cars - 1 < ai_capacity();
}

void race_boot(int ai) {
    if (!g_active || g_rp_replay_mode || ai < 0 || ai >= ai_count() || !ai_present(ai)) return;
    ai_boot(ai);
    results_car_gone(ai_slot(ai));
    if (g_watch == ai) g_watch = -1;
    g_rank_at = -1.0f;
    pitboxes_update();
}

/* Escape in the car (sub_4BD440, sub_4BBF70 as landmarks, spec_menus_seance_options 2.9). Exit Confirmation (0 none,
   1 races only, 2 always): with it, a small menu (the session paused) instead of the monitor at once; none in a race the
   player has finished. */
enum { EXIT_TO_MONITOR, EXIT_RESTART, EXIT_REPLAY, EXIT_CANCEL };

static int exit_items(int *ids) {
    int n = 0, ph = game_phase();
    ids[n++] = EXIT_TO_MONITOR;
    /* Restart Race (sub_4BBF70): a race in its phase 3 (the formation) or 5 to 8 (from the green to its end), as the
       command's (spec_commandes 11.4); not before the formation nor under the start's lights (phase 4). Until 27
       November 2026 the port offered it under the lights and not in the formation: on the grid before the green the
       real game's box holds "Exit To Monitor, Instant Replay, Cancel" (the user's picture of 27 November 2026). */
    if (race_session_is_race() && (ph == 3 || (ph >= 5 && ph <= 8))) ids[n++] = EXIT_RESTART;
    /* Instant Replay: while the session records. */
    if (replay_recording()) ids[n++] = EXIT_REPLAY;
    ids[n++] = EXIT_CANCEL;
    return n;
}

int race_exit_request(void) {
    int conf = (int)settings_value("Exit Confirmation", 1);
    int ask = conf >= 2 || (conf == 1 && race_session_is_race() && g_finish_status == 0);
    if (!g_active || !g_driving) return 0;
    if (g_net_mode && g_net_must_stop && !pl_ai()) {
        /* Must Be Stopped (sub_4BD440): in multiplayer a car the player drives goes back to the monitor only below
           2.5 m/s (its speed squared at most 6.25), or falling faster than 20 m/s. */
        float pos[3], rot[9], vel[3];
        phys_body(pos, rot, vel);
        if (vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2] > 6.25f && vel[1] > -20.0f) {
            say(lang_tr("Vehicle must be stopped before exiting in multiplayer"));
            return 0;
        }
    }
    if (!ask) {
        race_stop_drive();
        return 0;
    }
    g_exit_menu = 1;
    g_exit_sel = 0;
    /* The menu opened (sub_4BD440, its state 0 -> 1, single player): the session's pause flag kept (byte_AB8AC4); a
       session going on is paused (sub_4634E0(1)) and so is every voice and stream of the sound (sub_54A5E0, the sound
       system's method +20, sub_548890: each voice of the pool and each stream paused where it is). Until 23 November
       2026 the port only ran no step while the menu was open (main.c): the session's pause and the sound were left as
       they were, and the engine and the other loops went on sounding, frozen. */
    g_exit_was_paused = g_paused;
    /* Off the network only (sub_4BD440: sub_4634E0(1) and the sound's pause when sub_521C90 is 0): in multiplayer the
       session goes on under the box (main.c runs its frame and draws the box over it). Until 2 December 2026 the port
       paused it online too: a client's clock stood still, its car's states stopped, the others saw it disappear every
       2 s (the user's trial). */
    if (!g_paused && !g_net_mode) {
        g_paused = 1;
        sound_pause_car(1);
    }
    return 1;
}

/* The menu closed (sub_4BD440, its state 1): a pause the menu made is ended (sub_4634E0(0)) unless Instant Replay was
   chosen (the replay begins on the paused session, sub_44ACA0 restores that flag at its end); Cancel gives the sounds
   back where they were when the session goes on (sub_54A600, the method +24, sub_548900); every other choice stops
   every voice and stream (sub_54A620, the method +16, sub_548820, as the return to the monitor does), and what the
   cars still ask sounds again from nothing. */
static void exit_menu_close(int id) {
    g_exit_menu = 0;
    if (g_paused && !g_exit_was_paused && id != EXIT_REPLAY) {
        g_paused = 0;
        hud_message_remove(lang_tr("PAUSED"));
    }
    if (id == EXIT_CANCEL) {
        if (!g_paused) sound_pause_car(0);
        return;
    }
    sound_pause_car(0);
    sound_stop_all();
}

int race_exit_menu(const char **labels, int cap, int *sel) {
    static const char *const names[4] = {"Exit To Monitor", "Restart Race", "Instant Replay", "Cancel"};
    int ids[4], n, i;
    if (!g_exit_menu) return 0;
    if (g_net_mode && g_net_must_stop && !pl_ai()) {
        /* Online, Must Be Stopped: the box opened with the car stopped closes as Cancel once the car goes faster than 4
           m/s (its speed squared above 16) without falling faster than 20 m/s (sub_4BD440, state 1). */
        float pos[3], rot[9], vel[3];
        phys_body(pos, rot, vel);
        if (vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2] > 16.0f && vel[1] > -20.0f) {
            exit_menu_close(EXIT_CANCEL);
            return 0;
        }
    }
    n = exit_items(ids);
    /* The lines as the real game shows them: in English, even with FRENCH.DIC (whose "Cancel" and "Instant Replay" have
       their translations): the user's picture of 27 November 2026, a French game whose monitor reads "MONITEUR" and whose
       box reads "Exit To Monitor, Instant Replay, Cancel". The reading of sub_4BC010 found a lookup in the dictionary;
       the observation wins (AGENTS.md), what makes the game's lookup miss is not found. */
    for (i = 0; i < n && i < cap; i++) labels[i] = names[ids[i]];
    if (g_exit_sel >= n) g_exit_sel = n - 1;
    if (sel) *sel = g_exit_sel;
    return n < cap ? n : cap;
}

void race_exit_select(int line) {
    int ids[4];
    if (g_exit_menu && line >= 0 && line < exit_items(ids)) g_exit_sel = line;
}

void race_exit_key(int up, int down, int ok, int cancel) {
    int ids[4], n;
    if (!g_exit_menu) return;
    n = exit_items(ids);
    if (cancel) {
        exit_menu_close(EXIT_CANCEL);
        return;
    }
    if (up) g_exit_sel = (g_exit_sel + n - 1) % n;
    if (down) g_exit_sel = (g_exit_sel + 1) % n;
    if (g_exit_sel >= n) g_exit_sel = n - 1;
    if (ok) {
        int id = ids[g_exit_sel];
        exit_menu_close(id);
        if (id == EXIT_TO_MONITOR) race_stop_drive();
        else if (id == EXIT_RESTART) {
            snprintf(g_restart_note, sizeof(g_restart_note), "menu of Escape at %.1f s", g_clock);
            restart_race();
        }
        else if (id == EXIT_REPLAY) race_instant_replay();
    }
}

const char *race_results_file(void) {
    return results_last_file();
}

const char *race_restart_note(void) {
    return g_restart_note;
}

int race_green(void) {
    return g_active && g_green;
}

void race_watch_row(int row) {
    RaceStanding s[race_field_n()];
    int n = race_standings(s, race_field_n());
    if (row < 0 || row >= n) {
        g_watch = -1;
        return;
    }
    g_watch = s[row].ai;
}

int race_watched_ai(void) {
    return g_watch;
}

/* The car the cameras follow, which the HUD and the instruments show (dword_756A64): -1 ours. */
int race_follow_ai(void) {
    return g_follow_ai;
}

/* The player's lap distance cut on the line (the Automap's place of the player's car). */
float race_player_lap_dist(void) {
    AiScore me;
    if (!g_active) return 0;
    player_score(&me);
    return me.dist;
}

int race_map_lane(int ai) {
    /* The Automap's offset of a car (sub_4B9E70): in the pit lane (+10152) on a waypoint (+13140) of a branch, up when
       the point's pit side is set, else down; the car's waypoint is the steward's (the AIW point nearest its place,
       ai_track_here), looked for only while the car is in the lane. */
    AiTrackHere th;
    float pos[3], rot[9], vel[3];
    if (!g_active) return 0;
    if (ai == -2) {
        /* The safety car while it is shown: its lane flag is not kept by the port; its point of a branch stands for it. */
        float roll, steer;
        int body;
        if (!ai_safety_car(pos, rot, &roll, &steer, &body, 0, 0, 0, 0)) return 0;
    } else if (ai < 0) {
        if (!g_in_pits) return 0;
        player_place(pos);
    } else if (!ai_in_lane(ai) || !car_ai_rival(ai, pos, rot, vel)) {
        return 0;
    } else {
        ai_point(ai, pos);
    }
    if (!ai_track_here(pos, 0, &th) || th.wp < 0 || th.branch == 0) return 0;
    return track_pit_side(th.wp) ? -1 : 1;
}

int race_place(void) {
    RaceStanding s[race_field_n()];
    int n = race_standings(s, race_field_n()), i;
    for (i = 0; i < n; i++) {
        if (s[i].player) return i + 1;
    }
    return 1;
}

float race_sector(int index) {
    return index >= 0 && index < 2 ? g_sector[index] : 0;
}

int race_in_pits(void) {
    return g_in_pits;
}

int race_limiter(void) {
    return g_limiter;
}

int race_headlights(void) {
    return g_headlights;
}

int race_start_lights(int *count, int *lit) {
    int n = lights_count(), k;
    *count = n;
    *lit = 0;
    if (!race_session_is_race()) return 0;
    if (g_green) return CLK24(g_clock - g_green_time) < 10.0f ? 2 : 0;
    if (g_recon == 2) {
        /* The reconnaissance laps (sub_488900, phase 1): the start lights count the minutes left, 1 + whole minutes
           past one, at most 5 and at most their number. */
        float left = g_recon_end - g_clock;
        int m = left >= 240.0f ? 5 : left >= 180.0f ? 4 : left >= 120.0f ? 3 : left >= 60.0f ? 2 : 1;
        *lit = m < n ? m : n;
        return 1;
    }
    if (g_lights_t0 < 0) return 0;
    for (k = 1; k <= n; k++) {
        if (g_clock >= g_lights_t0 + 4.0f - (float)(n - k)) (*lit)++;
    }
    return 1;
}

const char *race_penalty(void) {
    if (g_pen_n > 0 && g_pen[0].type == PEN_STOP_GO) return "PENALTY: STOP/GO";
    if (g_pen_n > 0 && g_pen[0].type == PEN_DRIVE_THROUGH) return "PENALTY: DRIVE-THROUGH";
    if (g_pen_n > 0 && g_pen[0].type == PEN_LONGEST_LINE) return "PENALTY: LONGEST LINE";
    return "";
}

const char *race_message(void) {
    return g_message_time > 0 ? g_message : "";
}

/* ---------- What the HUD reads (spec_hud 5 to 7) ---------- */

void race_best_splits(int ai, float out[3]) {
    if (ai >= 0) {
        ai_best_splits(ai, out);
        return;
    }
    memcpy(out, g_best_split, sizeof(g_best_split));
}

static int hud_yellow(float dist, int status);

/* The session's fields of race_hud, with the timing of the watched AI car when ai >= 0 (spec_lcd_tableau 4.1: the LCD
   shows the watched car's data). */
void race_hud_car(int ai, RaceHud *h) {
    AiDash ad;
    AiScore sc;
    float now[2], prev = 0;
    memset(&sc, 0, sizeof(sc));
    race_hud(h);
    if (ai < 0 || !ai_dash(ai, &ad)) return;
    h->laps = ad.laps;
    h->sector = ai_score(ai, &sc) ? sc.tsec : 0;
    h->lap_dist = sc.dist;
    h->timed = ad.lap_start >= 0;
    h->lap_time = ad.lap_start >= 0 ? g_clock - ad.lap_start : 0;
    h->since_line = ad.lap_start >= 0 ? g_clock - ad.lap_start : 1e9f;
    h->last_lap = ad.last_lap;
    ai_best_splits(ai, h->best_split);
    ai_lap_splits(ai, now, &prev);
    h->split_now[0] = ad.last_lap;
    h->split_now[1] = now[0];
    h->split_now[2] = now[1];
    h->prev_best = prev;
    h->finish_status = race_session_is_race() ? ai_finish_status(ai) : 0;
    /* Its own instruments; the overheating and the engine of the damage picture stay the player's (sub_4B8CC0 asks the
       watched car to be the player's, sub_4B7170 reads the player's engine). */
    h->watched_ai = ai;
    h->control = 1;
    h->rpm = ad.rpm;
    h->speed = ad.speed;
    h->gear = ad.gear;
    h->up_rpm = ad.up_rpm;
    h->full_rpm = ad.rev_limit;
    h->fuel_frac = ad.fuel;
    h->overheat = 0;
    {
        float mult = (float)(int)settings_value("Fuel Consumption Multiplier", 1.0f);
        h->fuel_low = mult > 0 && 0.05f * mult > h->fuel_frac;
    }
    h->yellow_lit = hud_yellow(sc.dist, ai_caution_status(ai));
    h->penalty = 0;
    h->pit_state = ad.pit ? 1 : 0;
    h->follow = -1;
    h->in_pits = 0;
    memset(h->dent, 0, sizeof(h->dent));
    h->wing_gone[0] = h->wing_gone[1] = 0;
}

void race_hud(RaceHud *h) {
    const Session *s;
    AiYellowInfo yi;
    memset(h, 0, sizeof(*h));
    if (!g_active || !g_session_count) return;
    s = session();
    h->session = s->kind;
    h->green = g_green;
    h->laps = g_lap;
    h->laps_total = s->kind == SES_RACE ? laps_total() : s->laps > 0 ? s->laps : 0;
    h->sector = g_cur_sector;
    h->timed = g_lap_start >= 0 && !g_done;
    h->lap_time = g_lap_start >= 0 ? g_clock - g_lap_start : 0;
    h->since_line = g_line_clock >= 0 ? g_clock - g_line_clock : 1e9f;
    h->last_lap = g_last_lap;
    memcpy(h->split_now, g_split_now, sizeof(h->split_now));
    memcpy(h->best_split, g_best_split, sizeof(h->best_split));
    h->prev_best = g_prev_best;
    /* Time of day: the weather's (the session's start plus its clock x the weather's scale). */
    h->tod = (float)weather_day_seconds();
    /* Page 6: time left in a timed session, the time since the green otherwise (test day, lap race). */
    h->time_shown = -1.0f;
    if (g_green) {
        float start = s->kind == SES_RACE ? g_green_time : GREEN_DELAY;
        if (s->kind != SES_TEST && !(s->kind == SES_RACE && s->seconds <= 0) && s->seconds > 0) {
            h->time_kind = 1;
            h->time_shown = sim_fmaxf(0.0f, start + s->seconds - g_clock);
        } else {
            h->time_kind = s->kind == SES_TEST ? 0 : 2;
            h->time_shown = sim_fmaxf(0.0f, g_clock - start);
        }
    } else {
        h->time_kind = s->kind == SES_TEST ? 0 : (s->kind == SES_RACE && s->seconds <= 0) ? 2 : 1;
    }
    h->pit_state = g_pit_state == PIT_REQUESTED ? 1 : g_pit_state == PIT_APPROACH ? 2 : g_pit_state == PIT_SERVICE ? 3 :
                   g_pit_state == PIT_LEAVING ? 4 : 0;
    h->penalty = g_pen_n <= 0 ? 0 : g_pen[0].type == PEN_STOP_GO ? 2 : g_pen[0].type == PEN_DRIVE_THROUGH ? 1 : 0;
    h->finish_status = race_session_is_race() ? g_finish_status : 0;
    h->pits_closed = race_session_is_race() && (pits_closed_now() || (g_yel == YEL_LEAD && g_lap < leader_laps()));
    ai_yellow_info_peek(&yi);
    h->queued = race_session_is_race() && g_yel != YEL_NONE && yi.player_status == 10;
    h->next_pit_lap = next_pit_lap();
    h->fuel_k = ai_player_fuel_k();
    {
        /* The lap distance cut on the line, as the white and chequered icons read it (sub_4B8D70). */
        AiScore me;
        player_score(&me);
        h->lap_dist = me.dist;
    }
    h->in_pits = g_in_pits;
    memcpy(h->dent, g_zone_dent, sizeof(h->dent));
    h->wing_gone[0] = g_wing_gone[0];
    h->wing_gone[1] = g_wing_gone[1];
    {
        /* The watched car's instruments for the HUD (sub_51C120, sub_4B8CC0, sub_4B8D30, sub_4B60D0, sub_4B7170). */
        PhysProbe pr;
        PhysFx fx;
        const PhysSetting *rl = phys_setting_factory("ENGINE.RevLimit");
        float cap = phys_fuel_capacity(), mult = (float)(int)settings_value("Fuel Consumption Multiplier", 1.0f);
        int hot;
        phys_probe(&pr);
        phys_fx(&fx);
        h->watched_ai = -1;
        h->control = pl_ai() ? 1 : 0;
        h->ignition = phys_ignition();
        h->rpm = pr.rpm;
        h->speed = phys_speed();
        h->gear = phys_gear_shown();
        h->up_rpm = phys_upshift_rpm();
        h->full_rpm = rl ? rl->base + rl->step * (float)rl->setting : phys_rev_limit();
        h->fuel_frac = cap > 0 ? phys_fuel() / cap : 0;
        hot = fx.oil_warn > 0 && fx.oil > fx.oil_warn;
        h->overheat = hot && (int)settings_value("Failure Rate", settings_value("QUICK Failure Rate", 2)) != 0;
        h->fuel_low = mult > 0 && 0.05f * mult > h->fuel_frac;
        h->engine_state = phys_engine_dead() ? (fx.p[0] == 0 && fx.p[1] == 0 && fx.p[2] == 0 ? 3 : 2) : hot ? 1 : 0;
        h->yellow_lit = hud_yellow(h->lap_dist, yi.player_status);
        h->follow = -1;
        if (yi.player_status == 10 || (game_phase() == 3 && (g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING))) {
            AiQueueView qv;
            if (ai_queue_view(-9, &qv)) h->follow = qv.follow >= 0 ? qv.follow : qv.sc_on ? -2 : -1;
        }
    }
}

/* The yellow icon and LEDFY of a car (sub_4B60D0): a local yellow where it is; under a caution (phase 6) lit the first
   half of each second, or, for a car in the queue (status 10), lit while the caution is pending or the safety car is out. */
static int hud_yellow(float dist, int status) {
    if (g_green && local_yellow_at(dist)) return 1;
    if (!race_session_is_race() || game_phase() != 6) return 0;
    if (status != 10) return fmodf(g_clock, 1.0f) < 0.5f;
    {
        AiQueueView qv;
        return g_yel == YEL_PENDING || (ai_queue_view(-9, &qv) && qv.sc_on);
    }
}

int race_camera_kind(void) {
    switch (view_cam()) {
    case CAM_COCKPIT: return 0;
    case CAM_NOSE: return 1;
    case CAM_TV_COCKPIT: return 2;
    case CAM_ONBOARD: return 3;
    case CAM_SWINGMAN: return 4;
    default: return 5;
    }
}

/* ---------- replay playback (spec_replay 5 and 6) ---------- */

/* Our car's pose at the replay time (the physics keeps its own state, given back at the end). */
static void rp_pose_player(void) {
    ReplayView v;
    if (rp_view(-1, &v)) {
        memcpy(g_pos, v.pos, sizeof(g_pos));
        memcpy(g_rot, v.rot, sizeof(g_rot));
    }
}

/* Events of the frames crossed: a body impact of the followed car is heard. */
static void rp_event(int slot, int kind, const void *data, int size) {
    if (kind == REPLAY_EV_VEHICLE + 2 && size >= 6) {
        /* A car's compact state (spec_effets_restants 2.3: the game's vehicle event, class 1 / 2, 6 or 16 bytes). */
        int c = fx_car_of_slot(slot);
        if (c >= 0 && c <= RP_CARS) {
            memset(g_fx_rp_state[c], 0, VFX_STATE);
            memcpy(g_fx_rp_state[c], data, (size_t)(size < VFX_STATE ? size : VFX_STATE));
            g_fx_rp_on[c] = 1;
        }
        return;
    }
    if (kind == REPLAY_EV_VEHICLE) {
        /* A backfire (spec_effets 7.2): played on the car of the replay, its sound if it is the one heard. */
        int c = fx_car_of_slot(slot);
        if (c >= 0) vfx_backfire(c, replay_time());
        return;
    }
    if (kind == REPLAY_EV_WALLSKID && size >= 28) {
        float w[7];
        memcpy(w, data, sizeof(w));
        vfx_wallskid(replay_time(), w, w + 3, w[6]);
        return;
    }
    if (kind >= REPLAY_EV_OBJECT && kind < REPLAY_EV_OBJECT + OBJ_TYPES) {
        /* A free object's state (spec_circuits 4.8). */
        objects_replay_event(kind - REPLAY_EV_OBJECT, data, size, replay_time(), 0);
        return;
    }
    if (kind == REPLAY_EV_CHUNK) {
        /* A piece's half the air tore off (~Part Torn Off By The Air, the port's event). */
        objects_replay_chunk(data, size, replay_time(), 0);
        return;
    }
    if (kind == REPLAY_EV_IMPACT && size >= 16 && slot == rp_slot(g_follow_ai)) {
        float v;
        memcpy(&v, (const char *)data + 12, sizeof(v));
        if (v > g_rp_impact) g_rp_impact = v;
        return;
    }
    if (kind == REPLAY_EV_CONTACT && size >= (int)(4 * sizeof(float))) {
        /* A vehicle's sound (sub_491C60 class 2, sub-type 0 on a replayed vehicle -> sub_5AFDA0): its number, priority,
           volume and pitch, asked on that car. */
        const float *c = data;
        int car = fx_car_of_slot(slot);
        if (car >= 0) sound_vehicle_ask(car, (int)c[0], (int)c[1], c[2], c[3]);
        return;
    }
    rp_event_more(slot, kind, data, size);
}

/* A replayed car's tyre sounds (spec_son 3.5): per wheel, how close it is to the ground (10 x (ground + radius + 0.05 -
   the wheel's height), held to 0..1), the rolling and skid sounds of the block under it, and the hard-skid intensity
   of its recorded state (bits 3..5 of the wheel's byte, over 7; spec_effets 3.3). */
static void rp_tyre_sound(int car, const ReplayView *v, int roll[4], int skid[4], float contact[4], float hard[4]) {
    tyre_sound_at(car == 0 ? 0 : ai_body(car - 1), v->pos, v->rot, v->susp, car >= 0 && car <= RP_CARS && g_fx_rp_on[car] ? g_fx_rp_state[car] : 0,
                  roll, skid, contact, hard);
}

/* The followed car heard from its recorded state (engine, pedals, speed), as the game rebuilds these sounds. */
static void rp_car_sound(float dt) {
    SoundCarState s;
    ReplayView v;
    AiDash ad;
    int ai = g_follow_ai, k, dash = ai >= 0 && ai_dash(ai, &ad);
    if (!rp_view(ai, &v)) return;
    memset(&s, 0, sizeof(s));
    sound_car_watch(dash ? ad.veh_file : 0);
    s.rpm = v.engine * 9.5492966f;
    s.idle_rpm = dash && ad.idle_rpm > 0 ? ad.idle_rpm : phys_idle_rpm();
    s.max_rpm = dash && ad.rev_limit > 0 ? ad.rev_limit : phys_rev_limit();
    s.throttle = v.throttle;
    s.brake = v.brake;
    s.speed = sqrtf(v.vel[0] * v.vel[0] + v.vel[1] * v.vel[1] + v.vel[2] * v.vel[2]);
    s.gear = v.gear;
    sound_gear_owner(1 + ai, s.gear);
    /* A file with the game's vehicle sounds (class 2, 0) gives its gear changes and hits as events (rp_event): as in the
       game, whose replayed vehicles run no gearbox, none is made from the recorded gear or the port's impacts. */
    s.shifted_up = !replay_vehicle_sounds() && s.gear > g_sound_gear;
    s.shifted_down = !replay_vehicle_sounds() && s.gear < g_sound_gear;
    g_sound_gear = s.gear;
    for (k = 0; k < 4; k++) {
        s.wheel_speed[k] = s.speed;
        s.load[k] = (dash && ad.mass > 0 ? ad.mass : g_mass) * 2.45f;
    }
    if (replay_vehicle_sounds()) g_rp_impact = 0;
    s.impact = g_rp_impact;
    s.impact_impulse = g_rp_impact * g_mass;
    s.impact_kind = SOUND_HIT_WALL;
    g_rp_impact = 0;
    s.inside = race_camera_inside();
    s.non_player = ai >= 0 && !s.inside;
    /* A replayed car (spec_son 3.5): its vehicle, its place, its wheels' spins; its tyres from its recorded state. */
    s.car = 1 + ai;
    s.replayed = 1;
    if (dash && !sound_other_loaded(s.car, ad.veh_file)) other_sound_load(ai, ad.veh_file);
    memcpy(s.pos, v.pos, sizeof(s.pos));
    memcpy(s.rot, v.rot, sizeof(s.rot));
    memcpy(s.vel, v.vel, sizeof(s.vel));
    for (k = 0; k < 4; k++) s.wheel_spin[k] = v.wheel[k];
    rp_tyre_sound(1 + ai, &v, s.roll_id, s.skid_id, s.rp_contact, s.rp_skid);
    fx_sounds(&s, 1 + ai);
    sound_car_update(&s, dt);
    {
        /* The other replayed cars: engine and tyres from their recorded states. */
        int i, n = ai_count();
        for (i = -1; i < n; i++) {
            ReplayView o;
            SoundOther so;
            AiDash od;
            if (i == ai || !rp_view(i, &o)) continue;
            memset(&so, 0, sizeof(so));
            if (i >= 0) {
                if (!ai_dash(i, &od)) continue;
                if (!sound_other_loaded(1 + i, od.veh_file)) other_sound_load(i, od.veh_file);
                so.idle_rpm = od.idle_rpm;
                so.max_rpm = od.rev_limit;
            } else {
                so.idle_rpm = phys_idle_rpm();
                so.max_rpm = phys_rev_limit();
            }
            so.present = 1;
            memcpy(so.pos, o.pos, sizeof(so.pos));
            memcpy(so.vel, o.vel, sizeof(so.vel));
            so.rpm = o.engine * 9.5492966f;
            so.throttle = o.throttle;
            so.gear = o.gear;
            so.backfire = vfx_take_backfire_sound(1 + i);
            so.fire = vfx_fire(1 + i);
            so.replayed = 1;
            so.silent_shifts = replay_vehicle_sounds();
            rp_tyre_sound(1 + i, &o, so.roll_id, so.skid_id, so.rp_contact, so.rp_skid);
            sound_other(1 + i, &so);
        }
    }
    sound_field_frame(dt);
}

static void rp_instant_end(void) {
    replay_instant_close();
    g_rp_instant = 0;
    /* The session's pause flag as the replay found it (sub_44ACA0): a paused session's sounds paused with it (the
       instant replay chosen in the menu of Escape, which leaves the session paused). */
    if (g_paused) sound_pause_car(1);
    /* The objects as they were when the replay began; the soft pieces too (the replay drew their records). */
    objects_restore();
    objects_record(1);
    spin_soft_restore();
    /* The camera of the moment the replay began comes back, and our car's live pose. */
    g_camera = g_rp_saved_cam[0];
    g_vcam = g_rp_saved_cam[1];
    g_drive_k = g_rp_saved_cam[2];
    g_onboard = g_rp_saved_cam[3];
    g_spectator = g_rp_saved_cam[4];
    g_tcam_cur = g_rp_saved_cam[5];
    g_drone = g_rp_saved_drone;
    if (g_driving) {
        /* In the car the watched car and the free view's switch come back too (sub_44AD50: the camera commands of the
           replay may have moved them, race_commands_frame); the switch set again puts the free view's angles and
           offsets to zero (sub_436970). */
        g_drive_watch = g_rp_saved_watch;
        free_view_set(g_rp_saved_free);
    }
    refresh_pose();
    g_eye_valid = 0;
    g_lc_valid = 0;
    g_tc_reset = 1;
}

static void rp_instant_step(const RaceInput *in, float dt) {
    g_rear_look = 0;
    if (in->driving_cameras && !camera_director_armed()) press_driving();
    if (in->onboard_cameras && !camera_director_armed()) press_onboard();
    if (in->swingman_camera && !camera_director_armed()) press_swingman();
    if (in->spectator_cameras && !camera_director_armed()) press_spectator();
    if (in->tracking_cameras && !camera_director_armed()) press_tracking();
    {
        double before = replay_time();
        replay_step(dt, rp_event);
        if (replay_instant_state() == 3) {
            rp_instant_end();
            return;
        }
        /* The sky shows the replayed moment's time of day; the weather itself waits (the session is paused). */
        weather_view_time(replay_time());
        rp_objects_step(dt);
        rp_pose_player();
        fx_replay(dt);
        follow_set(0);
        cameras_replay_pending(before);
    }
    rp_car_sound(dt);
}

/* The active camera as the studio keeps it (spec_replay 9.3): the camera manager's group (sub_435F10: 1, 2, 4, 8 a
   group of the track's cameras, 9 their cycle; 11 nose, 12 cockpit, 13 TV cockpit, 14 onboard, 15 swingman), the
   camera's name, the watched car's slot. */
static void rp_camera_now(StudioCamera *c) {
    memset(c, 0, sizeof(*c));
    if (g_camera == CAM_TRACKSIDE) {
        c->group = g_tmode;
        if (g_tcam_cur >= 0 && g_tcam_cur < g_tcam_count) str_copy(c->name, sizeof(c->name), g_tcam[g_tcam_cur].name);
    } else {
        const LocalCam *lc = g_camera == CAM_SWINGMAN ? local_cam("SWINGMAN") : attached_cam(g_camera);
        c->group = g_camera == CAM_NOSE ? 11 : g_camera == CAM_COCKPIT ? 12 : g_camera == CAM_TV_COCKPIT ? 13 : g_camera == CAM_ONBOARD ? 14 : 15;
        if (lc) str_copy(c->name, sizeof(c->name), lc->name);
    }
    c->target = rp_slot(g_watch >= 0 && g_watch < ai_count() ? g_watch : -1);
}

/* A clip's camera made the active one (sub_541DE0, each frame of the studio's picture): its group; its camera by name
   when the view is on the track's cameras; its car. */
static void rp_camera_apply(const StudioCamera *c) {
    int i, n = ai_count();
    if (c->group >= 11 && c->group <= 15) {
        static const int cam_of[5] = {CAM_NOSE, CAM_COCKPIT, CAM_TV_COCKPIT, CAM_ONBOARD, CAM_SWINGMAN};
        if (g_camera != cam_of[c->group - 11]) {
            set_vehicle_view(cam_of[c->group - 11]);
            g_lc_valid = 0;
        }
    } else if (c->group == 1 || c->group == 2 || c->group == 4 || c->group == 8 || c->group == 9) {
        if (g_tcam_count > 0 && (g_camera != CAM_TRACKSIDE || g_tmode != c->group)) {
            g_camera = CAM_TRACKSIDE;
            g_tmode = c->group;
            g_tmask = c->group == 9 ? 1 : c->group;
            g_tc_reset = 1;
        }
        if (g_camera == CAM_TRACKSIDE && c->name[0] && (g_tcam_cur < 0 || strcasecmp(g_tcam[g_tcam_cur].name, c->name) != 0)) {
            for (i = 0; i < g_tcam_count; i++) {
                if (strcasecmp(g_tcam[i].name, c->name) == 0) {
                    g_tcam_cur = i;
                    g_tc_reset = 1;
                    break;
                }
            }
        }
    }
    if (c->target != rp_slot(g_watch >= 0 && g_watch < n ? g_watch : -1)) {
        if (c->target == rp_slot(-1)) g_watch = -1;
        for (i = 0; i < n && i < RP_CARS; i++) {
            if (rp_slot(i) == c->target) g_watch = i;
        }
    }
}

/* REPLAYCHANGEVEHICLE in a file's studio (sub_4C2F30 case 194 -> sub_44B5F0): the next car, then the active camera is the
   current clip's. */
void race_studio_camera_to_clip(void) {
    StudioCamera c;
    if (!race_replay_mode_on()) return;
    rp_camera_now(&c);
    studio_camera_changed(&c);
}

void race_studio_camera_now(StudioCamera *out) {
    rp_camera_now(out);
}

/* The clips' pictures on the studio's timeline (spec_replay 9.9, 16.5; sub_541B30, sub_543690): each clip a render
   target the size of its box on the screen, where the scene is drawn with the clip's camera at the replay's current
   time; made again when the clip is marked modified or its box's size changes by more than half. The menus ask for
   them while they are drawn (race_studio_thumb: the box, the clip's camera of the moment) and they are drawn at the
   start of the next frame, before the main view (race_studio_thumbs_exec), the way the rear view is; a place no clip
   asked for in a frame is freed. Targets like the others: a lost device makes them again cleared (the Vulkan backend),
   and they come back at the clip's next change, by the game's rule. */
#define RP_THUMBS 64
static struct {
    GlTarget t;
    StudioCamera cam;
    int taken, made, used, pending, w, h;
} g_thumb[RP_THUMBS];

unsigned race_studio_thumb(int clip, int w, int h) {
    int id = studio_clip_thumb(clip), k;
    if (w <= 0 || h <= 0) return 0;
    if (id < 1 || id > RP_THUMBS || !g_thumb[id - 1].taken) {
        for (k = 0; k < RP_THUMBS && g_thumb[k].taken; k++) {
        }
        if (k >= RP_THUMBS) return 0;
        memset(&g_thumb[k], 0, sizeof(g_thumb[k]));
        g_thumb[k].taken = 1;
        g_thumb[k].pending = 1;
        id = k + 1;
        studio_clip_set_thumb(clip, id);
    }
    k = id - 1;
    g_thumb[k].used = 1;
    g_thumb[k].w = w;
    g_thumb[k].h = h;
    studio_clip_cam(clip, &g_thumb[k].cam);
    if (studio_clip_take_dirty(clip)) g_thumb[k].pending = 1;
    if (g_thumb[k].made && (abs(w - g_thumb[k].t.w) * 2 > g_thumb[k].t.w || abs(h - g_thumb[k].t.h) * 2 > g_thumb[k].t.h)) g_thumb[k].pending = 1;
    return g_thumb[k].made ? g_thumb[k].t.tex : 0;
}

static void thumb_free(int k) {
    int i, n = studio_clip_count();
    if (g_thumb[k].made) glview_target_free(&g_thumb[k].t);
    memset(&g_thumb[k], 0, sizeof(g_thumb[k]));
    for (i = 0; i < n; i++) {
        if (studio_clip_thumb(i) == k + 1) studio_clip_set_thumb(i, 0);
    }
}

/* sub_543690 for each picture to make: the clip's camera made the active one, the cameras' pass, the scene drawn into
   the target (its shadow maps and reflection maps first, as before any view), then the camera of the clip that holds
   the current time made the active one again (sub_541C80). */
void race_studio_thumbs_exec(void) {
    static unsigned targets_epoch;
    StudioCamera before, cur;
    int k, any = 0;
    if (gfx_targets_epoch() != targets_epoch) {
        /* The targets' pictures lost (the PC's device made again: cleared): every picture made again. */
        targets_epoch = gfx_targets_epoch();
        for (k = 0; k < RP_THUMBS; k++) {
            if (g_thumb[k].made) g_thumb[k].pending = 1;
        }
    }
    for (k = 0; k < RP_THUMBS; k++) {
        if (!g_thumb[k].taken) continue;
        if (!g_thumb[k].used) {
            thumb_free(k);
            continue;
        }
        g_thumb[k].used = 0;
        if (g_thumb[k].pending) any = 1;
    }
    if (!any || !g_active || !replay_file_active() || !race_monitor_visible()) return;
    rp_camera_now(&before);
    g_cam_thumbs = 1;
    for (k = 0; k < RP_THUMBS; k++) {
        GlTarget *t = &g_thumb[k].t;
        uint64_t t0 = prof_now();
        if (!g_thumb[k].taken || !g_thumb[k].pending) continue;
        g_thumb[k].pending = 0;
        if (g_thumb[k].made && (t->w != g_thumb[k].w || t->h != g_thumb[k].h)) {
            glview_target_free(t);
            g_thumb[k].made = 0;
        }
        if (!g_thumb[k].made) {
            if (!glview_target_create(t, g_thumb[k].w, g_thumb[k].h, 1)) continue;
            g_thumb[k].made = 1;
        }
        rp_camera_apply(&g_thumb[k].cam);
        follow_set(1);
        cameras_step(0, 0);
        race_draw_prepare(0, 0, (float)t->w, (float)t->h, 1);
        if (!g_dp.view) continue;
        shadow_maps_exec();
        if (track_mappers()) {
            static const float k_up[3] = {0, 1, 0};
            track_mappers_frame(g_dp.eye, g_dp.target, g_dp.have_up ? g_dp.up : k_up, track_lens_fov(g_dp.lens[0]), g_dp.lens[1] > 0 ? g_dp.lens[1] : 0.5f,
                                g_dp.range[0] > 0 ? g_dp.range[0] : 1000.0f);
        }
        g_dp.view = 0;
        glview_target_bind(t, 0);
        view_draw(0, 0, (float)t->w, (float)t->h, g_dp.eye, g_dp.target, g_dp.have_up ? g_dp.up : 0);
        glview_target_bind(0, 0);
        if (g_dp.attached) spin_set_view(SPIN_VIEW_OUTSIDE);
        {
            char line[160];
            snprintf(line, sizeof(line), "studio: clip picture %d drawn %dx%d, camera group %d \"%s\", car slot %d, %.2f ms of the CPU", k + 1,
                     t->w, t->h, g_thumb[k].cam.group, g_thumb[k].cam.name, g_thumb[k].cam.target, (double)(prof_now() - t0) / 1000.0);
            glview_log(line);
        }
    }
    g_cam_thumbs = 0;
    rp_camera_apply(studio_clip_camera(&cur) ? &cur : &before);
    follow_set(1);
    cameras_step(0, 0);
}

/* ~Standing Water in a file's playback: the ponds' records up to the replay's time (from the start again when it went
   back), the runoff from the replayed rain. */
static double g_rp_water_t = -1.0e30;

static void rp_water_one(int slot, int kind, const void *data, int size) {
    (void)slot;
    if (kind == REPLAY_EV_WATER) water_replay_apply(data, size);
    else if (kind == REPLAY_EV_DRY) water_surface_replay_apply(data, size);
}

static void rp_water_frame(void) {
    double t = replay_time();
    if (!water_present()) return;
    if (t < g_rp_water_t) {
        water_replay_reset();
        water_surface_replay_reset();
        g_rp_water_t = -1.0e30;
    }
    if (t > g_rp_water_t) replay_events(g_rp_water_t, t, rp_water_one);
    {
        /* the journal, every 10 s of the replay */
        if (floor(t / 10.0) != floor(g_rp_water_t / 10.0)) {
            char line[200], st[160];
            water_state_line(st, sizeof(st));
            snprintf(line, sizeof(line), "water replay: t %.1f s, %s", t, st);
            glview_log(line);
            if (water_surface_present()) {
                char sl[400], ss[320];
                water_surface_line(ss, sizeof(ss));
                snprintf(sl, sizeof(sl), "dryline replay: t %.1f s, %s", t, ss);
                glview_log(sl);
            }
        }
    }
    g_rp_water_t = t;
    water_replay_rain(weather_rain());
}

static void rp_file_step(float dt) {
    StudioCamera cam;
    if (!replay_file_active()) return;
    /* A new timeline's clip takes the active camera (sub_5455E0); the picture shows the clip's (sub_50C600). */
    rp_camera_now(&cam);
    replay_studio_camera(&cam);
    if (g_monitor_seen && studio_clip_camera(&cam)) rp_camera_apply(&cam);
    double before = replay_time();
    /* The weather of a playback (sub_5C3C80 with the replay's time): its states come from the file's events, the smoothed
       clouds run with the replay's time moved, the time of day is the replayed moment's. */
    replay_step(dt, rp_event);
    weather_replay_frame((float)(replay_time() - before));
    weather_view_time(replay_time());
    rp_water_frame();
    rp_objects_step(dt);
    rp_pose_player();
    fx_replay(dt);
    if (g_monitor_seen) {
        follow_set(1);
        cameras_replay_pending(before);
        rp_car_sound(dt);
    }
}

static int rp_instant_begin(void);

/* The Instant Replay command (sub_4527B0, every frame of the session in real time, in the car and at the monitor alike;
   spec_replay 5.1, spec_commandes 11.1): only while the session records (Record Replays or Record Hotlaps at its start),
   never with the menu of Escape open; again, or Escape, ends it. In the car the session pauses under it; at the monitor
   it plays as the monitor's replay (the tape delay, rp_monitor_frame). */
int race_instant_replay(void) {
    if (!g_active || g_rp_replay_mode || g_exit_menu) return 0;
    /* Not in the car in a multiplayer session (spec_multijoueur 8.7, spec_replay 5); nor at the monitor with ~Online
       Monitor Replay 0 (the session would wait for it). */
    if (net_active() && (g_driving || !port_on(PORT_ONLINE_MONITOR_REPLAY)) && !g_rp_instant) return 0;
    if (g_rp_instant) {
        /* Instant Replay again: the end. */
        replay_instant_finish();
        return 1;
    }
    return rp_instant_begin();
}

/* The instant replay at the monitor (spec_replay 11): Auto Monitor Replay raises the request at the return to the
   monitor (sub_4BC7C0, byte_752593); the next frame of the recording starts it (sub_44DDE0), paused session, at the
   monitor's camera; the monitor then says "Tape Delay: n s". */

static void rp_monitor_step(float dt) {
    double before = replay_time();
    replay_step(dt, rp_event);
    if (replay_instant_state() == 3) {
        rp_instant_end();
        return;
    }
    weather_view_time(replay_time());
    rp_objects_step(dt);
    rp_pose_player();
    fx_replay(dt);
    if (g_monitor_seen) {
        follow_set(1);
        cameras_replay_pending(before);
        rp_car_sound(dt);
    }
}

/* At the monitor: 1 when the frame was the instant replay's (the session waits). */
static int rp_monitor_frame(float dt) {
    if (g_rp_monitor_req && g_net_mode && !port_on(PORT_ONLINE_MONITOR_REPLAY)) {
        /* ~Online Monitor Replay 0: not online (the session never waits there; port.h) */
        g_rp_monitor_req = 0;
        say("replay: the monitor's instant replay not played online (~Online Monitor Replay 0): the session goes on");
    }
    if (g_rp_monitor_req && !g_rp_instant && !g_driving && !g_rp_replay_mode) {
        g_rp_monitor_req = 0;
        rp_instant_begin();
    }
    if (!g_rp_instant || g_driving) return 0;
    rp_monitor_step(dt);
    return 1;
}

/* The monitor's text (sub_4C96A0): the replay's delay behind the session, rounded (sub_481B70), during it. */
int race_tape_delay(void) {
    if (!g_active || !g_rp_instant) return 0;
    return (int)lrint(g_clock - replay_time());
}

static int rp_instant_begin(void) {
    if (!replay_recording()) return 0;
    if (!replay_instant_start(g_clock, settings_value("Allow Letterboxing", 1) > 0.5f)) return 0;
    g_rp_saved_cam[0] = g_camera;
    g_rp_saved_cam[1] = g_vcam;
    g_rp_saved_cam[2] = g_drive_k;
    g_rp_saved_cam[3] = g_onboard;
    g_rp_saved_cam[4] = g_spectator;
    g_rp_saved_cam[5] = g_tcam_cur;
    g_rp_saved_drone = g_drone;
    g_rp_saved_watch = g_drive_watch;
    g_rp_saved_free = g_free;
    g_rp_instant = 1;
    g_rp_frame_lead = g_shown_lead;
    /* The objects' live state is kept for the end; they replay from the start of the window (spec_circuits 4.8). The
       soft pieces' live states too: the replay draws their records (spin_car_soft_play). */
    objects_save();
    objects_record(0);
    spin_soft_save();
    g_rp_live = g_clock;
    rp_objects_seek(replay_time());
    rp_pose_player();
    /* The marks laid after the replay's start go (spec_effets 2.2); the effects replay from the window's start. */
    particles_rewind(replay_time());
    memset(g_fx_rp_on, 0, sizeof(g_fx_rp_on));
    g_fx_rp_t = replay_time();
    g_eye_valid = 0;
    g_lc_valid = 0;
    return 1;
}

void race_instant_replay_stop(void) {
    if (g_rp_instant) replay_instant_finish();
}

int race_instant_active(void) {
    return g_rp_instant;
}

void race_replay_mode(int on) {
    /* ~Standing Water: the session's water kept while a file plays, the file's own from its start */
    if (on && !g_rp_replay_mode) {
        water_save();
        water_replay_reset();
        water_surface_save();
        water_surface_replay_reset();
    } else if (!on && g_rp_replay_mode) {
        water_restore();
        water_surface_restore();
    }
    g_rp_water_t = -1.0e30;
    if (!on) phys_set_upgrade_code(0, 0, 0);
    g_rp_replay_mode = on;
    g_rp_mapped = 0;
    /* A file played back moves the objects by its events only; its first step puts them at the replay's time. */
    objects_record(!on);
    g_rp_obj_t = -1.0e30;
}

int race_replay_mode_on(void) {
    return g_active && g_rp_replay_mode;
}

/* A file's hub events and the records of its soft pieces, every one at once (its seeks and its way back read the cars'
   hubs and pieces at their time). */
static void rp_hub_all(int slot, int kind, const void *data, int size) {
    if (kind == REPLAY_EV_HUB) hub_replayed(fx_car_of_slot(slot), data, size);
    if (kind == REPLAY_EV_SOFT) soft_rec_piece(slot, data, size);
}

void race_replay_map(int player_slot, const int *ai_slots, int n) {
    int i;
    g_rp_player_slot = player_slot;
    for (i = 0; i < RP_CARS; i++) g_rp_ai_slot[i] = i < n ? ai_slots[i] : -1;
    g_rp_mapped = 1;
    /* ~Hub Damage: the file's hubs, by car and time; the records of its soft pieces (a file written before 25 November
       2026 has none: its pieces are run again). */
    hubs_clear();
    soft_hist_clear();
    replay_events(-1.0e30, 1.0e30, rp_hub_all);
    {
        char line[160];
        unsigned kept;
        size_t bytes;
        soft_hist_size(&kept, &bytes);
        snprintf(line, sizeof(line), "replay: the soft pieces %s (%u records, %u KiB)", g_soft_tl ? "drawn from the file's records" : "run again (no records)", kept,
                 (unsigned)((bytes + 1023) / 1024));
        glview_log(line);
    }
    {
        /* The file's weather seed at once (its event is at the session's start: a seek past it would not give it). */
        unsigned char p[8];
        int size = replay_port_event(REPLAY_EV_WEATHER_SEED, p, (int)sizeof(p));
        if (size >= 5) weather_seed_replayed(p, size);
    }
    g_watch = -1;
    g_last_follow = -2;
}

/* REPLAYCHANGEVEHICLE: the next car for the camera (ours, then the AI cars in turn). */
void race_watch_next(void) {
    int n = ai_count();
    g_watch = g_watch + 1 >= n ? -1 : g_watch + 1;
}

int race_replay_slot(void) {
    int ai = !g_rp_instant && g_watch >= 0 && g_watch < ai_count() ? g_watch : -1;
    return rp_on() ? rp_slot(ai) : -1;
}

/* The followed car's driver and gauges at the replay time (replay page texts); 0 outside a replay. */
int race_replay_car(char *driver, size_t cap, float *speed, float *rpm, int *gear) {
    ReplayView v;
    int ai = !g_rp_instant && g_watch >= 0 && g_watch < ai_count() ? g_watch : -1;
    if (!rp_view(ai, &v)) return 0;
    if (driver && cap) {
        char team[32], cls[16];
        if (ai < 0) apps_driver(driver, cap, team, sizeof(team), cls, sizeof(cls));
        else ai_driver(ai, driver, cap, team, sizeof(team), cls, sizeof(cls));
    }
    if (speed) *speed = sqrtf(v.vel[0] * v.vel[0] + v.vel[1] * v.vel[1] + v.vel[2] * v.vel[2]);
    if (rpm) *rpm = v.engine * 9.5492966f;
    if (gear) *gear = v.gear;
    return 1;
}

/* ---------- The cameras' manager's commands of each frame (spec_commandes 10) ---------- */

/* View Next / Previous / Original Vehicle (spec_commandes 10.2; sub_43B830, sub_435E00, sub_43B8C0): the car whose place
   is the watched one's - 1 (Next: the one ahead) or + 1 (Previous: behind), round past the first and the last, a car
   not in the field skipped; nothing when no other is found; Original: one's own. Each leaves the spectator mode and the
   free view first; the onboard index is kept within the new car's list (follow_set). watch: the car the cameras follow
   (g_drive_watch in the car, the monitor's g_watch there). */
static void view_vehicle(int dir, int *watch) {
    int cap = race_field_n(), n, i, me = -1;
    RaceStanding st[cap > 0 ? cap : 1];
    /* The drone camera stays: it may come back behind the new car (port choice ~Drone Camera). */
    if (!drone_on()) leave_spectator();
    if (dir == 0) {
        *watch = -1;
        return;
    }
    n = race_standings(st, cap);
    for (i = 0; i < n; i++) {
        if (st[i].ai == (g_follow_ai >= 0 ? g_follow_ai : -1)) me = i;
    }
    if (me < 0 || n < 2) return;
    for (i = 1; i < n; i++) {
        int k = ((me + dir * i) % n + n) % n;
        if (st[k].ai < 0 || ai_present(st[k].ai)) {
            *watch = st[k].ai;
            return;
        }
    }
}

/* Push To change camera view (spec_cameras 1.9; sub_43A270): once a press (its own latch). Out of the swingman: from the
   TV cockpit (k = 2) to the swingman with k back to 0, else as Driving Cameras; in the swingman: as Driving Cameras, k
   then 0. Cycle: nosecam, cockpit, TV cockpit, swingman. */
static void camera_change(void) {
    if (view_cam() != CAM_SWINGMAN) {
        if (g_drive_k == 2) {
            leave_spectator();
            set_vehicle_view(CAM_SWINGMAN);
            g_drive_k = 0;
            return;
        }
        press_driving();
        return;
    }
    press_driving();
    g_drive_k = 0;
}

/* The swingman's adjustments (spec_cameras 1.6, 4.4; sub_4390B0, sub_433A30), on the frame's real time while held, in the
   swingman only: Up / Down the pitch offset -0.5 / +0.5 rad/s within PitchLimits ([-b, -a] degrees; [-2.95, -0.01] rad
   without the key), Left / Right the heading +2 / -2 rad/s, Zoom In / Out the radius -6 / +6 m/s within RadiusLimits;
   the smoothed angles move by as much (no lag); Reset: the offset (-0.2, 0), the radius kept. */
static void swingman_adjust(const unsigned char *on, float dt) {
    const LocalCam *c = local_cam("SWINGMAN");
    float lo = -2.95f, hi = -0.01f, dp = 0, dh = 0;
    if (!g_swing_set) {
        swing_ori(c, &g_swing_ori[0], &g_swing_ori[1]);
        g_swing_r = swing_radius(c);
        g_swing_set = 1;
    }
    if (c && c->have_pitch_limits) {
        hi = sim_fmaxf(-1.5707964f, sim_fminf(1.5707964f, -c->pitch_limits[0] * 3.14159265f / 180.0f));
        lo = sim_fminf(hi, sim_fmaxf(-3.11f, -c->pitch_limits[1] * 3.14159265f / 180.0f));
    }
    if (on[CTL_SWINGMAN_UP]) dp -= 0.5f * dt;
    if (on[CTL_SWINGMAN_DOWN]) dp += 0.5f * dt;
    if (on[CTL_SWINGMAN_LEFT]) dh += 2.0f * dt;
    if (on[CTL_SWINGMAN_RIGHT]) dh -= 2.0f * dt;
    if (dp != 0) {
        float was = g_swing_ori[0];
        g_swing_ori[0] = sim_fmaxf(lo, sim_fminf(hi, was + dp));
        g_swing_pitch += g_swing_ori[0] - was;
    }
    if (dh != 0) {
        g_swing_ori[1] = wrap_angle(g_swing_ori[1] + dh);
        g_swing_yaw = wrap_angle(g_swing_yaw + dh);
    }
    if (on[CTL_SWINGMAN_ZOOM_IN]) g_swing_r -= 6.0f * dt;
    if (on[CTL_SWINGMAN_ZOOM_OUT]) g_swing_r += 6.0f * dt;
    if (c && c->radius_limits[1] > c->radius_limits[0]) g_swing_r = sim_fmaxf(c->radius_limits[0], sim_fminf(c->radius_limits[1], g_swing_r));
    if (on[CTL_SWINGMAN_RESET]) {
        g_swing_ori[0] = -0.2f;
        g_swing_ori[1] = 0;
    }
}

/* The free view at every frame (spec_commandes 10.4; sub_43B8E0, sub_439DD0): the mouse turns it (heading + dx x Freelook
   Mouse Yaw Speed x k, pitch - dy x Freelook Mouse Pitch Speed x k, k = the camera's vertical field / 1.309 rad); Cam Turn
   Left / Right, Tilt Up / Down and Tilt Left / Right accelerate heading, pitch and bank (Freelook Keyboard Yaw / Pitch
   Accel, 4 rad/s2 for the bank) up to their speeds (Freelook Keyboard Yaw / Pitch Speed, 1.5 rad/s), slowing at their
   Decel (4 for the bank) without them; heading round 2 pi, pitch within +-pi/2. Cam Move Forward / Backward / Right / Left
   / Down / Up move the view along its axes at Freemove Forward / Right / Down Speed x (1 - 0.9 Cam Move Slowly), on twice
   the frame's time for a car's camera (five times for a track's); Cam Zoom In / Out scale its field by 1 -+ 0.9 x their
   value x that time, the horizontal field kept under 170 degrees and the vertical over 3. */
static void free_view_frame(const RaceInput *in, float dt) {
    const float *v = in->cmd_value;
    float k = 1.0f, a[3] = {0, 0, 0}, dm = dt * (g_camera == CAM_TRACKSIDE ? 5.0f : 2.0f), slow = 1.0f - v[CTL_CAM_SLOW_MOVE] * 0.9f;
    float lim[3], dec[3], acc[2];
    int i;
    if (g_dp.lens[0] > 0) k = g_dp.lens[0] * 3.14159265f / 180.0f / 1.309f;
    if (in->mouse_dx) g_free_ang[1] += (float)in->mouse_dx * settings_value("Freelook Mouse Yaw Speed", 0.004f) * k;
    if (in->mouse_dy) g_free_ang[0] -= (float)in->mouse_dy * settings_value("Freelook Mouse Pitch Speed", 0.004f) * k;
    acc[0] = settings_value("Freelook Keyboard Pitch Accel", 4.0f);
    acc[1] = settings_value("Freelook Keyboard Yaw Accel", 4.0f);
    lim[0] = settings_value("Freelook Keyboard Pitch Speed", 1.5f);
    lim[1] = settings_value("Freelook Keyboard Yaw Speed", 1.5f);
    lim[2] = 1.5f;
    dec[0] = settings_value("Freelook Keyboard Pitch Decel", 4.0f);
    dec[1] = settings_value("Freelook Keyboard Yaw Decel", 4.0f);
    dec[2] = 4.0f;
    if (v[CTL_CAM_TILT_UP] != 0) a[0] = acc[0] * dt;
    if (v[CTL_CAM_TILT_DOWN] != 0) a[0] -= acc[0] * dt;
    if (v[CTL_CAM_TURN_LEFT] != 0) a[1] = -acc[1] * dt;
    if (v[CTL_CAM_TURN_RIGHT] != 0) a[1] += acc[1] * dt;
    if (v[CTL_CAM_TILT_LEFT] != 0) a[2] = -4.0f * dt;
    if (v[CTL_CAM_TILT_RIGHT] != 0) a[2] += 4.0f * dt;
    for (i = 0; i < 3; i++) {
        if (a[i] != 0) {
            g_free_spd[i] = sim_fmaxf(-lim[i], sim_fminf(lim[i], g_free_spd[i] + a[i]));
        } else if (g_free_spd[i] > 0) {
            g_free_spd[i] = sim_fmaxf(0.0f, g_free_spd[i] - dt * dec[i]);
        } else if (g_free_spd[i] < 0) {
            g_free_spd[i] = sim_fminf(0.0f, g_free_spd[i] + dt * dec[i]);
        }
        g_free_ang[i] += dt * g_free_spd[i];
    }
    if (g_free_ang[1] > 6.2831855f) g_free_ang[1] -= 6.2831855f;
    else if (g_free_ang[1] < 0) g_free_ang[1] += 6.2831855f;
    g_free_ang[0] = sim_fmaxf(-1.5707964f, sim_fminf(1.5707964f, g_free_ang[0]));
    {
        /* The moves along the view as it is turned now, kept in the camera's own axes. */
        float f = settings_value("Freemove Forward Speed", 2.0f) * dm * slow, r = settings_value("Freemove Right Speed", 2.0f) * dm * slow;
        float dn = settings_value("Freemove Down Speed", 2.0f) * dm * slow;
        float m[3] = {(v[CTL_CAM_MOVE_RIGHT] - v[CTL_CAM_MOVE_LEFT]) * r, (v[CTL_CAM_MOVE_UP] - v[CTL_CAM_MOVE_DOWN]) * dn,
                      (v[CTL_CAM_MOVE_FORWARD] - v[CTL_CAM_MOVE_BACKWARD]) * f};
        float ch = sim_cosf(g_free_ang[1]), sh = sim_sinf(g_free_ang[1]), cp = sim_cosf(g_free_ang[0]), sp = sim_sinf(g_free_ang[0]);
        /* Pitch about the right axis, then heading about the up axis (heading toward the right). */
        float y1 = m[1] * cp + m[2] * sp, z1 = m[2] * cp - m[1] * sp;
        g_free_off[0] += m[0] * ch + z1 * sh;
        g_free_off[1] += y1;
        g_free_off[2] += z1 * ch - m[0] * sh;
    }
    {
        float z = v[CTL_CAM_ZOOM_IN] * 0.9f - v[CTL_CAM_ZOOM_OUT] * 0.9f;
        if (z != 0) {
            float nz = g_free_zoom * (1.0f - z * dm), fy = g_dp.lens[0] > 0 ? g_dp.lens[0] : 45.0f;
            float fx = 2.0f * sim_atan2f(sim_tanf(fy * 3.14159265f / 360.0f) * 4.0f / 3.0f, 1.0f) * 180.0f / 3.14159265f;
            if (fx / g_free_zoom * nz <= 170.0f && fy / g_free_zoom * nz > 3.0f) g_free_zoom = nz;
        }
    }
}

/* The 11 aids' commands (spec_commandes 13, spec_aides 1.3; sub_461870 -> sub_4610D0), at every frame of the session in
   real time: the player file's key goes one level up, back to 0 past the smaller of its range's top and the session's
   cap (single player: the Multiplayer.ini "Allowed ..." tops, the same as the keys'); an aid the session forbids (cap 0)
   says "<aid>: Disallowed" without emptying the centre; otherwise the message centre is emptied and "<aid>: <state>"
   said: Off, Upshifts / Downshifts / On for the box, else On or Low for 1 (On when the key's range is 0..1), High or
   Medium for 2 (High when it is 0..2), High for 3. The message is the label, one space, then the state or "Disallowed",
   the label and the state each through the dictionary, in that order (sub_4610D0, a buffer of 128 bytes): with
   FRENCH.DIC "Antipatinage: Faible". Until 27 November 2026 the port wrote both in English. The car takes the new level
   at its next call (aids_read). */
static void aid_commands(const unsigned char *on) {
    static const struct {
        int cmd;
        const char *key, *label;
        float def;
        int top;
    } k_aid[11] = {
        {CTL_STEERING_HELP, "Steering Help", "Steering Help:", 1, 3},     {CTL_OPPOSITE_LOCK, "Opposite Lock", "Opposite Lock:", 1, 1},
        {CTL_BRAKING_HELP, "Brake Help", "Braking Help:", 1, 2},          {CTL_STABILITY_CONTROL, "Stability Control", "Stability Control:", 1, 2},
        {CTL_SPIN_RECOVERY, "Spin Recovery", "Spin Recovery:", 1, 1},     {CTL_INVULNERABILITY, "Invulnerability", "Invulnerability:", 1, 1},
        {CTL_AUTO_SHIFTING, "Shift Mode", "Auto Shifting:", 3, 3},        {CTL_TRACTION_CONTROL, "Throttle Control", "Traction Control:", 1, 3},
        {CTL_ANTILOCK_BRAKES, "Antilock Brakes", "Anti-lock Brakes:", 1, 2}, {CTL_AUTO_PIT_LANE, "Autopit", "Auto Pit Lane:", 1, 1},
        {CTL_AUTO_CLUTCH, "Auto Clutch", "Auto Clutch:", 1, 1},
    };
    int a;
    for (a = 0; a < 11; a++) {
        char text[128];
        const char *state;
        int v, cap = k_aid[a].top;
        if (!on[k_aid[a].cmd]) continue;
        if (cap <= 0) {
            snprintf(text, sizeof(text), "%s %s", lang_tr(k_aid[a].label), lang_tr("Disallowed"));
            say(text);
            continue;
        }
        /* The PLR's Difficulty goes to 0, Custom, before the level steps, as an aid changed in the options does
           (sub_4610D0's first write, sub_4D6200 for the APP_SPINBOX_DRIVINGAIDS_* spinners; spec_aides 1.3). */
        settings_put("Difficulty", 0.0f);
        v = (int)settings_value(k_aid[a].key, k_aid[a].def) + 1;
        if (v > (k_aid[a].top < cap ? k_aid[a].top : cap)) v = 0;
        settings_put(k_aid[a].key, (float)v);
        if (v == 0) state = "Off";
        else if (k_aid[a].cmd == CTL_AUTO_SHIFTING) state = v == 1 ? "Upshifts" : v == 2 ? "Downshifts" : "On";
        else if (v == 1) state = k_aid[a].top == 1 ? "On" : "Low";
        else if (v == 2) state = k_aid[a].top == 2 ? "High" : "Medium";
        else state = "High";
        hud_clear_messages();
        snprintf(text, sizeof(text), "%s %s", lang_tr(k_aid[a].label), lang_tr(state));
        say(text);
    }
}

/* The commands race_commands_frame takes at every frame (the aids, the camera manager's presses): the main loop does not
   keep them for the next frame that runs steps (main.c step_commands), or a press read on a frame without a step would
   act twice (17 November to 23 November 2026, at a PC's frame rate: an aid went two levels up, Toggle Free Move did
   nothing, View Next skipped a car). */
int race_frame_command(int cmd) {
    return (cmd >= CTL_STEERING_HELP && cmd <= CTL_AUTO_CLUTCH) || cmd == CTL_CAMERA_CHANGE || cmd == CTL_VIEW_NEXT || cmd == CTL_VIEW_PREVIOUS ||
           cmd == CTL_VIEW_ORIGINAL || cmd == CTL_TOGGLE_FREE_MOVE;
}

/* A paused session in the car (spec_commandes 1.4, 11.2): the game's world loop still runs at every frame, its time 0
   (sub_4625A0 -> sub_461870 is skipped only at the monitor and in a replay), so the car's commands of sub_461870 act
   there as when it goes on: Reset Force Feedback, Pit Request, Speed Limiter, the brake bias and its repeat, the
   boost, Ignition, Starter, the seat and the mirror (on the frame's real time, dbl_9D5C70), Toggle AI Control, Driver
   Hot Swap and the hardware plugins (sub_539CC0, every frame of the session); Toggle Mirror is the camera manager's
   (sub_4390B0), which runs too. No step runs: they are taken here, on the main thread, before the views are prepared.
   Until 23 November 2026 the port dropped them (the frame has no step to carry them).
   Headlights and Horn are read by the player's vehicle's pass of the frame (sub_5A6500, type 0, in the car), which the
   session's loop runs at every frame, pause and the box of Escape included (sub_463F90 -> sub_4420A0): the switch turns
   over in the pause, and the horn's flag goes up while it is held, its request (sound 57) on a voice pool paused with
   the session (sub_54A5E0): it does not sound. The real game, 27 November 2026 (the user's check): in the pause the
   headlights switch, the horn is silent. The port's horn flag waits for the next step (race_update), its sound paused
   meanwhile alike. Until 27 November 2026 the Headlights command was dropped in the pause. */
static void paused_car_commands(const RaceInput *in, float dt) {
    if (in->pit_request) pit_request_command();
    if (in->cmd_on[CTL_TOGGLE_MIRROR]) toggle_mirror();
    if (in->headlights) headlights_command();
    car_commands(in, dt);
}

/* The camera manager's commands read at every frame (sub_43B8E0, sub_4390B0, sub_433A30; spec_commandes 10): Push To
   change camera view, View Next / Previous / Original Vehicle on the given watched car, Toggle / Zero Free Move and the
   free view, the swingman's adjustments, Cam Move with the free view off. */
static void camera_manager_commands(const RaceInput *in, float dt, int *watch) {
    const unsigned char *on = in->cmd_on;
    const float *v = in->cmd_value;
    /* Push To change camera view, once a press. */
    if (!on[CTL_CAMERA_CHANGE]) g_cc_armed = 1;
    else if (g_cc_armed) {
        g_cc_armed = 0;
        camera_change();
    }
    if (on[CTL_VIEW_NEXT]) view_vehicle(-1, watch);
    if (on[CTL_VIEW_PREVIOUS]) view_vehicle(1, watch);
    if (on[CTL_VIEW_ORIGINAL]) view_vehicle(0, watch);
    if (*watch >= ai_count() || (*watch >= 0 && !ai_present(*watch))) *watch = -1;
    /* Toggle Free Move: on while the session runs and it is off, else off. Zero Free Move held: all back to zero. */
    if (on[CTL_TOGGLE_FREE_MOVE]) free_view_set(!g_free);
    if (on[CTL_ZERO_FREE_MOVE]) {
        memset(g_free_ang, 0, sizeof(g_free_ang));
        memset(g_free_spd, 0, sizeof(g_free_spd));
        memset(g_free_off, 0, sizeof(g_free_off));
        g_free_zoom = 1.0f;
    } else if (g_free) {
        free_view_frame(in, dt);
    }
    if (view_cam() == CAM_SWINGMAN) swingman_adjust(on, dt);
    /* The free view off: Cam Move moves the drawn view for this frame only, by its value x the controller file's
       HMD Left/Right, Up/Down and Fore/Aft Range (sub_43A4C0, sub_43ACC0). */
    if (!g_free) {
        g_cam_move[0] = (v[CTL_CAM_MOVE_RIGHT] - v[CTL_CAM_MOVE_LEFT]) * settings_value("HMD Left/Right Range", 0.15f);
        g_cam_move[1] = (v[CTL_CAM_MOVE_DOWN] - v[CTL_CAM_MOVE_UP]) * settings_value("HMD Up/Down Range", 0.15f);
        g_cam_move[2] = (v[CTL_CAM_MOVE_FORWARD] - v[CTL_CAM_MOVE_BACKWARD]) * settings_value("HMD Fore/Aft Range", 0.15f);
    } else {
        memset(g_cam_move, 0, sizeof(g_cam_move));
    }
}

void race_commands_frame(const RaceInput *in, float dt) {
    if (!g_active) return;
    /* The aids act in the pause too (sub_461870 runs at every frame of the session in the car). */
    if (g_driving && !g_rp_instant && !g_rp_replay_mode) aid_commands(in->cmd_on);
    /* The box of Escape included: it pauses the session (sub_4634E0(1)) and the world loop still runs under it
       (sub_463F90 calls sub_4BD440, then sub_4420A0 and sub_4625A0, at every frame): the real game changes the aids
       and switches the headlights there too (the user's check of 27 November 2026). */
    if (g_driving && g_paused && !g_rp_instant && !g_rp_replay_mode) paused_car_commands(in, dt);
    /* The camera manager's commands of the frame (sub_43C7B0 -> sub_43B8E0) run in an instant replay too: only the
       Replay Studio locks them (byte_74EF6C). */
    if (g_driving && !g_rp_replay_mode && !camera_director_armed()) camera_manager_commands(in, dt, &g_drive_watch);
    /* The Quick Chat commands of a multiplayer session (spec_multijoueur 4.2, spec_commandes 15): the player file's
       Quick Chat #n sent as a chat line (net.c paces them, one every 0.667 s). */
    if (net_active()) {
        int k;
        for (k = 0; k < 12; k++) {
            char key[24], text[160];
            if (!in->cmd_on[CTL_QUICK_CHAT_1 + k]) continue;
            snprintf(key, sizeof(key), "Quick Chat #%d", k + 1);
            if (profile_get(key, text, sizeof(text))) net_quick_chat(text);
        }
    }
    commands_save();
}

/* The monitor (spec_commandes 1.4): the game's session loop runs its camera manager there as in the car (sub_463F90 calls
   sub_43C7B0 whether the interface is shown or not, byte_AB8ADC), on the monitor's watched car; the car's own commands
   (sub_461870) return at the monitor, the HUD's (sub_4BAE20) and Restart Race (sub_482F60) are read in the car only. The
   five camera commands as the monitor's own camera button presses them (race_camera_press); Toggle use of hardware
   plugins every frame of the session (sub_539CC0). A file played back keeps its own commands (the replay's page). */
void race_monitor_commands(const RaceInput *in, float dt) {
    /* The studio of a replay reads no camera command, but the drone camera's (port choice ~Drone Camera). */
    if (g_active && g_rp_replay_mode && in->spectator_cameras && port_on(PORT_DRONE_CAMERA)) press_drone();
    if (!g_active || g_driving || g_rp_replay_mode) return;
    /* The automatic director armed (sub_43C7B0: sub_43C210 in place of the commands) reads none of them. */
    if (!camera_director_armed()) {
        if (in->driving_cameras) press_driving();
        if (in->onboard_cameras) press_onboard();
        if (in->swingman_camera) press_swingman();
        if (in->spectator_cameras) press_spectator();
        if (in->tracking_cameras) press_tracking();
        camera_manager_commands(in, dt, &g_watch);
    }
    /* Passenger Select (sub_52D580): in multiplayer, a machine without a car of its own rides the car it watches. */
    if (g_net_mode && in->cmd_on[CTL_PASSENGER_SELECT]) net_passenger_select(g_watch);
    looks_of(in);
    hw_plugins_command(in->cmd_on);
}

/* Port tool (the "cmd state:" lines of the test word cmd=): the car watched, the free view, the swingman's adjustments. */
void race_camera_note(char *out, size_t cap) {
    snprintf(out, cap, "watched %s%d, free view %d (pitch %.3f heading %.3f bank %.3f, offset %.2f %.2f %.2f, zoom %.3f), swingman %s (%.3f, %.3f, r %.2f)",
             g_follow_ai >= 0 ? "ai" : "own ", g_follow_ai, g_free, g_free_ang[0], g_free_ang[1], g_free_ang[2], g_free_off[0], g_free_off[1],
             g_free_off[2], g_free_zoom, g_swing_set ? "set" : "file", g_swing_ori[0], g_swing_ori[1], g_swing_r);
}

/* Display Vehicle Labels (spec_commandes 12.1; sub_4BA630): see race.h. Main thread, after the view is prepared. */
static int label_project(const float p[3], float w, float h, float *sx, float *sy) {
    float f[3], u[3], r[3], d[3], len, z, t;
    static const float up0[3] = {0, 1.0f, 0};
    int k;
    for (k = 0; k < 3; k++) f[k] = g_dp.target[k] - g_dp.eye[k];
    len = sqrtf(dot3f(f, f));
    if (len < 1e-6f || g_dp.lens[0] <= 0 || w <= 0 || h <= 0) return 0;
    for (k = 0; k < 3; k++) f[k] /= len;
    memcpy(u, g_dp.have_up ? g_dp.up : up0, sizeof(u));
    cross3f(u, f, r);
    len = sqrtf(dot3f(r, r));
    if (len < 1e-6f) return 0;
    for (k = 0; k < 3; k++) r[k] /= len;
    cross3f(f, r, u);
    for (k = 0; k < 3; k++) d[k] = p[k] - g_dp.eye[k];
    z = dot3f(d, f);
    if (z < 0.1f) return 0;
    t = sim_tanf(g_dp.lens[0] * 3.14159265f / 360.0f);
    *sx = 0.5f * w * (1.0f + dot3f(d, r) / z / t / (w / h));
    *sy = 0.5f * h * (1.0f - dot3f(d, u) / z / t);
    /* Inside the picture's margins (5 % at the sides, 1 % at the top and bottom). */
    return *sx >= 0.05f * w && *sx <= 0.95f * w && *sy >= 0.01f * h && *sy <= 0.99f * h;
}

int race_labels(RaceLabel *out, int cap, float w, float h, int only_laggy) {
    int n = 0, i, k, ahead = -2;
    float range = g_camera == CAM_TRACKSIDE ? 400.0f : 175.0f;
    if (!g_active || cap <= 0) return 0;
    /* In a formation or behind the safety car, the car to follow (the one placed ahead of the player) comes first. */
    if (race_session_is_race() && ((g_race_started && !g_green) || g_yel != YEL_NONE)) {
        int fn = race_field_n(), sn, me = -1;
        RaceStanding st[fn > 0 ? fn : 1];
        sn = race_standings(st, fn);
        for (i = 0; i < sn; i++) {
            if (st[i].player) me = i;
        }
        if (me > 0) ahead = st[me - 1].ai;
    }
    for (i = -1; i < ai_count(); i++) {
        float pos[3], rot[9], lo[3], hi[3], cg[3], p[3], dv[3], dist, sx, sy;
        RaceLabel lab;
        lab.laggy = 0;
        if (i < 0) {
            /* The safety car while it is shown, collidable or not (a client's: the server's, Safety Car Collidable its). */
            if (only_laggy || !ai_sc_label(pos, rot, &hi[1])) continue;
            str_copy(lab.text, sizeof(lab.text), lang_tr("Safety Car")); /* sub_4BA630 */
        } else {
            char team[8], cls[8];
            float lat = 0;
            int remote, laggy = 0;
            if (!ai_present(i) || (ai_in_garage(i) && i != g_follow_ai)) continue;
            /* Labels off, Display Laggy Labels on: only a remote car whose node lags past Collision Fade Thresh
               (sub_524010). */
            remote = net_car_latency(i, &lat, &laggy);
            if (only_laggy && !laggy) continue;
            car_ai_pose(i, pos, rot);
            if (!ai_rival_box(i, lo, hi, cg)) hi[1] = 1.2f;
            ai_driver(i, lab.text, sizeof(lab.text), team, sizeof(team), cls, sizeof(cls));
            if (remote) {
                /* A remote car's label ends with its latency, " [n]" ms (sub_524090). */
                size_t m = strlen(lab.text);
                snprintf(lab.text + m, sizeof(lab.text) - m, " [%d]", (int)(fabsf(lat) * 1000.0f + 0.5f));
            }
            lab.laggy = laggy;
        }
        for (k = 0; k < 3; k++) {
            p[k] = pos[k] + rot[3 + k] * (hi[1] + 0.25f);
            dv[k] = p[k] - g_dp.eye[k];
        }
        dist = sqrtf(dot3f(dv, dv));
        if (dist <= 3.0f || dist >= range || !label_project(p, w, h, &sx, &sy)) continue;
        lab.x = sx;
        lab.y = sy;
        lab.dist = dist;
        lab.size = 0.55f - 0.275f * dist / range;
        /* Sorted by distance, the car to follow first; the farthest left out past cap. */
        {
            int at = n, first = i == ahead && i >= 0;
            while (at > 0 && (first || (!(out[at - 1].dist < 0) && out[at - 1].dist > dist))) at--;
            if (first) lab.dist = -1.0f;
            if (at >= cap) continue;
            if (n < cap) n++;
            memmove(&out[at + 1], &out[at], (size_t)(n - 1 - at) * sizeof(*out));
            out[at] = lab;
        }
    }
    for (i = 0; i < n; i++) {
        if (out[i].dist < 0) out[i].dist = 0;
    }
    return n;
}

int race_net_temp_body(void) {
    if (g_temp_body < 0) {
        char vrel[PATH_CAP], vdir[PATH_CAP], path[PATH_CAP], line[PATH_CAP + 96];
        int k;
        const char *root = apps_root();
        rfm_config_value(root, "VehiclesDir", "GameData\\Vehicles\\", vrel, sizeof(vrel));
        for (k = 0; vrel[k]; k++) {
            if (vrel[k] == '\\') vrel[k] = '/';
        }
        while (k > 0 && vrel[k - 1] == '/') vrel[--k] = 0;
        if (!resolve_from(root, vrel, vdir, sizeof(vdir))) snprintf(vdir, sizeof(vdir), "%s/%s", root, vrel);
        g_temp_body = find_ci(vdir, "MultiplayerVehicle.SCN", path, sizeof(path)) ? spin_load_body(path) : 0;
        snprintf(line, sizeof(line), "net: the temporary vehicle (Delay Vehicle Graphics): %s, body %d", g_temp_body > 0 ? path : "none", g_temp_body);
        glview_log(line);
    }
    return g_temp_body > 0 ? g_temp_body : 0;
}

int race_net_delay_graphics(void) {
    /* sub_480B90: not a dedicated server, the option on, a multiplayer session, not the race; and, in the port, this
       machine's player in his car (at the monitor sub_4BC7C0 loads them at once). */
    return g_active && g_net_mode && g_driving && !race_session_is_race() && net_option("Delay Vehicle Graphics", 1) > 0.5f;
}

/* The delayed graphics given back (sub_481640 from sub_4BC7C0 at the monitor and from sub_461680 at a session's start). */
static void delayed_graphics_load(const char *when) {
    int n = ai_temp_bodies_off();
    if (n > 0) {
        char line[160];
        snprintf(line, sizeof(line), "net: Delay Vehicle Graphics: %d car(s) shown with their own graphics now (%s)", n, when);
        glview_log(line);
    }
}

void race_seating(int *count, int *own, int *role) {
    /* The car the cameras show (dword_756A64): the one watched, else this machine's own. */
    int v = g_driving ? g_follow_ai : (g_watch >= 0 ? g_watch : g_follow_ai);
    *count = 1;
    *own = -1;
    *role = -1;
    if (!g_active) return;
    if (g_net_mode) {
        net_seating(v, count, own, role);
        return;
    }
    /* Off line: the player's car's drivers (the VEH's), a field car one; no seat of this machine (sub_5283B0 without a
       session). */
    if (v < 0) *count = g_driver_n > 0 ? g_driver_n : 1;
}

/* ---------- The multiplayer's session (net.c; spec_multijoueur 8, 12) ---------- */

void race_net_mode(int mode) {
    g_net_mode = mode == 1 || mode == 2 ? mode : 0;
    if (g_net_mode != 2) g_nc_on = 0;
    /* A client's safety car is the server's (spec_multijoueur 8.9). */
    ai_set_sc_remote(g_net_mode == 2);
}

/* A client's session takes the server's number (step 5: a client that takes the server over goes on with the session's
   numbers, which its clients follow). */
void race_net_serial(unsigned serial) {
    g_serial = serial;
}

unsigned race_session_serial(int *how) {
    if (how) *how = g_session_how;
    return g_serial;
}

int race_session_table(int *kind, float *seconds, int *laps, int cap) {
    int i, n = g_session_count < cap ? g_session_count : cap;
    for (i = 0; i < n; i++) {
        kind[i] = g_sessions[i].kind;
        seconds[i] = g_sessions[i].seconds;
        laps[i] = g_sessions[i].laps;
    }
    return n;
}

void race_net_sessions(const int *kind, const float *seconds, const int *laps, int n) {
    int i;
    g_ns_n = 0;
    for (i = 0; kind && i < n && i < 8; i++) {
        if (kind[i] < SES_TEST || kind[i] > SES_RACE) continue;
        g_ns_kind[g_ns_n] = kind[i];
        g_ns_secs[g_ns_n] = seconds[i] > 0 ? seconds[i] : 0;
        g_ns_laps[g_ns_n++] = laps[i] > 0 ? laps[i] : 0;
    }
}

/* The server's steward as its race control (spec_multijoueur 8.5, 8.9): the phase and the start's times (the game's class 3
   subtypes 10 and 11), the caution's state, the laps the cautions added, the local yellows (the slow cars' lap distances
   and how long they stay: the port's form of the sector flags the game sends in each car's scoring record, sub_469940). */
void race_net_control_get(NetControl *c) {
    int k;
    memset(c, 0, sizeof(*c));
    c->serial = (uint16_t)g_serial;
    c->formation_t0 = c->lights_t0 = c->green_at = c->green_time = -1.0f;
    if (!g_active || !g_session_count) return;
    c->session = (uint8_t)session()->kind;
    c->phase = (uint8_t)game_phase();
    c->started = (uint8_t)(g_race_started != 0);
    c->walk = (uint8_t)(g_walk_on != 0);
    c->green = (uint8_t)(g_green != 0);
    {
        /* The race's length (the weekend's last session; /racelength may change it). */
        const Session *r = &g_sessions[g_session_count - 1];
        c->race_laps = (uint16_t)(r->laps > 0 ? (r->laps < 1500 ? r->laps : 1500) : 0);
        c->race_minutes = (uint16_t)(r->seconds > 0 ? (r->seconds < 86400.0f ? r->seconds / 60.0f + 0.5f : 1440) : 0);
    }
    if (race_session_is_race()) {
        c->yellow = (uint8_t)(g_yel >= 0 && g_yel <= YEL_RESTART ? g_yel : 0);
        c->pits_closed = (uint8_t)pits_closed_now();
        c->checkered = (uint8_t)(g_checkered || ai_checkered());
        c->extra_laps = (uint16_t)(g_extra_laps > 0 ? (g_extra_laps < 1000 ? g_extra_laps : 1000) : 0);
        /* Its safety car (the game's class 3 subtypes 24 to 27): in the session, leading, waiting, going in, parked. */
        c->sc = (uint8_t)ai_sc_bits();
    }
    if (g_race_started && g_formation_t0 >= 0) c->formation_t0 = g_formation_t0;
    if (g_lights_t0 >= 0) {
        c->lights_t0 = g_lights_t0;
        c->green_at = g_green_at;
    }
    if (g_green && g_green_time >= 0) c->green_time = g_green_time;
    for (k = 0; k < SEV_CARS - 1 && c->zones < NET_ZONES; k++) {
        if (!(g_local_until[k] > g_clock)) continue;
        c->zone_dist[c->zones] = g_local_d[k] < 0 ? 0 : g_local_d[k] > 1.0e5f ? 1.0e5f : g_local_d[k];
        c->zone_until[c->zones++] = g_local_until[k];
    }
}

void race_net_control_set(const NetControl *c) {
    if (!c) {
        g_nc_on = 0;
        return;
    }
    g_nc = *c;
    g_nc_on = 1;
}

/* The server's start in multiplayer (sub_489470, sub_488900, sub_4844A0; spec_multijoueur 8.9): the presentation at the
   race's loading, a formation (or a rolling start) at 35 s of the session's clock (5 s offline), a standing start's lights
   once the clock has passed 32 s; whoever is in his car (the port's offline start waits for the player: race_start_drive).
   Its phase changes and the lights' launch go to the clients as its race control (net.c). */
static void net_host_rule(void) {
    if (!race_session_is_race() || g_race_started || g_recon == 1 || g_recon == 2 || g_no_player) return;
    if (walkthrough() || g_clock >= (g_start_mode == START_STANDING ? 32.0 : 35.0)) race_procedure_begin();
}

/* A client's step under the server's race control (g_nc): the local yellows and the caution's state as the server's; in a
   race the start's procedure begun with the server's, its presentation ended with it, the lights launched at the server's
   times (start_lights takes them), the green with the server's (its time kept for the race's timed end). */
static void net_follow(void) {
    int k;
    if (!g_nc_on || !g_session_count || g_nc.session != session()->kind) return;
    if (g_sessions[g_session_count - 1].kind == SES_RACE) {
        /* The race's length as the server has it now (/racelength); the minutes compared as they travel (whole). */
        Session *r = &g_sessions[g_session_count - 1];
        int m = r->seconds > 0 ? (int)(r->seconds / 60.0f + 0.5f) : 0;
        r->laps = g_nc.race_laps;
        if (m != g_nc.race_minutes) r->seconds = g_nc.race_minutes * 60.0f;
    }
    for (k = 0; k < SEV_CARS; k++) g_local_until[k] = -1.0f;
    for (k = 0; k < g_nc.zones && k < SEV_CARS - 1; k++) {
        g_local_d[k] = g_nc.zone_dist[k];
        g_local_until[k] = g_nc.zone_until[k];
    }
    if (!race_session_is_race()) return;
    /* The server's safety car: in the session, leading, waiting for the head, going in (spec_multijoueur 8.9). */
    ai_net_sc(g_nc.sc);
    if (g_nc.yellow != g_yel) {
        /* The caution's messages as the server's steward says them at its start (caution_start); the other states only
           change the flag, the pits and the text (race_flags). */
        char line[96];
        if (g_yel == YEL_NONE && g_nc.yellow == YEL_PENDING) caution_start();
        snprintf(line, sizeof(line), "race control: the caution's state %d (the server's) at %.2f s", g_nc.yellow, g_clock);
        ai_note(line);
        g_yel = g_nc.yellow;
    }
    /* The pits closed as the server's steward has them (the caution's states 1 and 2): the client's own car's stop
       judged by them (closed_pit_served). */
    if (g_yel == YEL_PENDING || g_yel == YEL_CLOSED) g_yel_close = g_nc.pits_closed;
    g_extra_laps = g_nc.extra_laps;
    if (g_green) return;
    if (g_nc.started && !g_race_started && g_recon != 1 && g_recon != 2) race_procedure_begin();
    if (!g_race_started) return;
    if (g_walk_on && !g_nc.walk) {
        cinema_stop();
        g_walk_on = 0;
        ai_note("phase 2: ended by the server");
        procedure_go();
    }
    if (!g_walk_on && g_nc.lights_t0 >= 0 && g_lights_t0 < 0) {
        if (g_start_mode == START_FORMATION) form_lights();
        else start_lights();
    }
    if (g_nc.green) {
        go_green();
        if (g_nc.green_time >= 0) g_green_time = g_nc.green_time;
    }
}

/* The server's grid (spec_multijoueur 8.4): the player's place (0-based) on a client; the car moved there when it waits
   on the grid already, the formation's files made again. */
void race_net_grid_place(int place) {
    if (!g_active || place < 0 || place >= GAME_SLOTS || place == g_weekend.grid_slot) return;
    g_weekend.grid_slot = place;
    if (!race_session_is_race() || g_race_started) return;
    if (g_start_mode == START_FORMATION || g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING)
        ai_files_load(g_start_mode == START_FORMATION ? 1 : 2, formation_vf(), race_pit_vp(), g_weekend.grid_slot);
    place_on_grid();
}

/* The client's own car's garage as the server searched it (spec_multijoueur 8.10, net.c): kept for the weekend as its own
   search would be; the car put there again while it waits at the monitor, else its stall for the stops from now on. */
/* A passenger (spec_multijoueur 6.2, sub_52AE90 -> sub_5BC880): the monitor watches the car ridden from its cockpit
   (ai: its field entry; -1 stops). */
void race_net_ride(int ai) {
    if (!g_active || g_driving) return;
    if (ai < 0 || ai >= ai_count() || !ai_present(ai)) {
        g_watch = -1;
        return;
    }
    g_watch = ai;
    leave_spectator();
    g_lc_valid = 0;
    set_vehicle_view(CAM_COCKPIT);
}

/* A hot swap's countdown in the message centre (sub_461870, sub_52D580): "You Lose Control In:" or "You Gain Control
   In:", n, "second(s)", posted again each frame (the text before taken out by its part). */
void race_net_countdown(const char *part, const char *text) {
    if (!g_active) return;
    hud_message_remove_containing(part);
    if (text && text[0]) hud_message(text, 3);
}

/* The driver's machine hands its car over at a hot swap (sub_52D580's participant whose slot another node now drives:
   its vehicle becomes a remote one, sub_59F670(2, 1)): the player leaves the car without retiring, the car back in its
   garage; the session goes on (the passenger's view, race_net_ride). */
void race_net_hand_car(void) {
    if (!g_active || !g_driving) return;
    if (pl_ai()) ai_drop();
    g_exit_menu = 0;
    g_driving = 0;
    g_eye_valid = 0;
    g_view_valid = 0;
    sound_car_mode(SOUND_CAR_MONITOR);
    to_start();
    body_reset("handed over at a driver swap");
    g_driver_changes++;
    results_driver_changes(0, g_driver_changes);
}

/* The co-driver's machine takes the car (sub_52D580's passenger with the take-over bit: its vehicle the player's, the
   physics made again from it, sub_581220, then sub_59F670(0, 1) and sub_572CE0, "GO!"): getting in, then the car in
   motion where this machine shows it (sub_59F670 from a remote car: its shown place, axes and velocity, every body of the
   car given that velocity, sub_5780E0), the inner state of the driver's machine put back (the tyres, the discs, the
   wheels' damage, the fuel, the aero damage, the engine's life), its laps; the setup given before (Driver Swap Setups). */
int race_net_take_car(const float pos[3], const float rot[9], const float vel[3], int in_pits, const PhysInner *in, int laps) {
    if (!g_active || g_no_player || g_rp_replay_mode) return 0;
    if (!g_driving) race_start_drive();
    if (pl_ai()) ai_drop();
    phys_take_moving(pos, rot, vel, in);
    crash_reset();
    g_in_pits = in_pits != 0;
    g_garage4 = 0;
    g_pit_mark = 0;
    g_pit_wp = -1;
    g_worker.state = 0;
    crew_placed();
    phys_set_pit_lane(g_in_pits);
    g_lap = laps > 0 ? laps : 0;
    g_left_garage = 1;
    refresh_pose();
    g_eye_valid = 0;
    g_driver_changes++;
    results_driver_changes(0, g_driver_changes);
    say(lang_tr("GO!"));
    return 1;
}

int race_player_ai(void) {
    return g_active && pl_ai();
}

int race_net_vehicle(const char *veh_path, const unsigned char code[8]) {
    static unsigned char loaded_code[8];
    static int loaded;
    char line[PATH_CAP + 160];
    if (!g_active || g_no_player || g_rp_replay_mode || g_driving || !veh_path || !veh_path[0] || !code) return 0;
    if (loaded && strcasecmp(g_veh_path, veh_path) == 0 && memcmp(loaded_code, code, 8) == 0) return 1;
    sim_exclusive("swap car");
    /* Its levels from its record's code in every reading (the player's VEH taken as a replay takes an entry's). */
    phys_set_upgrade_code(0, 0, 0);
    phys_set_upgrade_code(veh_path, 0, code);
    sound_car_load(veh_path);
    {
        static SpinUpgradePick picks[32];
        const char *types[32];
        int levels[32], n = phys_veh_levels(veh_path, 0, types, levels, 32), i;
        for (i = 0; i < n; i++) {
            picks[i].type = types[i];
            picks[i].level = levels[i];
        }
        spin_race_model(veh_path, picks, n);
    }
    crew_liveries();
    cockpit_reserve_mirror();
    phys_set_upgrades(0, 0, 0);
    phys_load(veh_path);
    steering_car();
    {
        PhysPartModel pm;
        if (spin_part_model(0, &pm)) phys_set_part_model(&pm);
    }
    g_mass = phys_hdv("GENERAL", "Mass", 0, 1000.0f);
    load_cameras(g_cin_gdb, veh_path);
    {
        const LocalCam *ck = local_cam("COCKPIT");
        float eye[3] = {0, 0, 0};
        if (ck) add3(g_eyepoint, ck->pos, eye);
        phys_head_setup(veh_path, eye);
    }
    veh_value(veh_path, "PitGroup");
    if (!g_veh_value[0]) veh_value(veh_path, "Team");
    str_copy(g_pit_group, sizeof(g_pit_group), g_veh_value);
    str_copy(g_veh_path, sizeof(g_veh_path), veh_path);
    str_copy(g_cin_veh, sizeof(g_cin_veh), veh_path);
    memcpy(loaded_code, code, 8);
    loaded = 1;
    to_start();
    snprintf(line, sizeof(line), "net: the slot's car loaded as this machine's: %s, %s", veh_path, phys_upgrade_note());
    glview_log(line);
    return 1;
}

void race_net_results_take(int ai, int to_player) {
    int slot;
    if (!g_active || g_rp_replay_mode || ai < 0 || ai >= ai_count()) return;
    slot = ai_slot(ai);
    if (to_player) {
        char name[48], team[32], cls[16];
        unsigned char code[8];
        apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        results_car(0, name, g_veh_path, 1);
        if (phys_def_upgrade_code(0, code)) results_car_code(0, code);
        results_car_take(0, slot);
    } else {
        results_car_take(slot, 0);
    }
}

void race_net_score_get(AiNetScore *o) {
    memset(o, 0, sizeof(*o));
    o->laps = g_lap;
    o->lap_open = g_lap_start >= 0;
    o->lap_start = g_lap_start >= 0 ? g_lap_start : -1.0f;
    o->s1 = g_s1_seen;
    o->split[0] = g_sector[0];
    o->split[1] = g_sector[1];
    o->best = g_best_lap;
    o->best_split[0] = g_best_split[1];
    o->best_split[1] = g_best_split[2];
    o->last = g_last_lap;
}

void race_net_score_set(const AiNetScore *s) {
    if (!g_active) return;
    g_lap = s->laps > 0 ? s->laps : 0;
    g_lap_start = s->lap_open ? s->lap_start : -1.0f;
    g_s1_seen = s->s1;
    g_sector[0] = s->split[0];
    g_sector[1] = s->split[1];
    g_split_now[1] = s->split[0];
    g_split_now[2] = s->split[1];
    g_cur_sector = s->split[1] > 0 ? 2 : s->split[0] > 0 ? 1 : 0;
    g_best_lap = s->best;
    g_best_split[0] = s->best;
    g_best_split[1] = s->best_split[0];
    g_best_split[2] = s->best_split[1];
    g_last_lap = s->last;
    if (s->lap_open) g_line_clock = s->lap_start;
    ai_player_lap(g_lap, -1.0f);
}

void race_net_drivers(const char (*names)[64], int n) {
    int k;
    if (!g_active || !names || n < 1) return;
    if (n > 4) n = 4;
    for (k = 0; k < 4; k++) str_copy(g_driver_name[k], sizeof(g_driver_name[k]), k < n ? names[k] : "");
    g_driver_n = n;
    g_driver_cur = 0;
    g_net_drivers = 1;
    g_pl[PL_DRIVER].count = g_driver_n;
    if (g_pl[PL_DRIVER].option >= g_driver_n) g_pl[PL_DRIVER].option = 0;
    if (g_pl[PL_DRIVER].posed >= g_driver_n) g_pl[PL_DRIVER].posed = 0;
    settings_driver_labels((const char (*)[64])g_driver_name, g_driver_n);
    results_drivers(0, (const char (*)[64])g_driver_name, g_driver_n, g_driver_cur);
}

int race_net_pit_swap(char *name, size_t cap, double *at) {
    if (g_net_pit_swap < 1 || g_net_pit_swap >= g_driver_n) {
        g_net_pit_swap = -1;
        return 0;
    }
    str_copy(name, cap, g_driver_name[g_net_pit_swap]);
    *at = g_net_pit_at;
    g_net_pit_swap = -1;
    return 1;
}

static int g_pilot_m;

int race_test_pilot(float vmax_kmh, int grid_slot, RaceInput *in) {
    static int hint = -1;
    static double next_log = -1.0, last_shift = -1.0e9, in_t0 = -1.0;
    TrackPoint p, q;
    float v = phys_speed(), dist = 0, look, d[3], lx, lz, target, rpm, lim;
    int wp, k, n, g;
    if (!g_active || !g_driving || g_rp_replay_mode || pl_ai()) {
        in_t0 = -1.0;
        return 0;
    }
    in->forced = 1;
    in->steer = in->throttle = in->brake = in->handbrake = 0;
    if (race_session_is_race() && !g_green) {
        in->brake = 1.0f;
        return 1;
    }
    if (grid_slot > 0 && !race_session_is_race() && g_in_pits && !g_left_garage) {
        /* Out of the garage onto the grid slot, 2 s after getting in. */
        if (in_t0 < 0 || g_clock < in_t0) in_t0 = g_clock;
        if (g_clock - in_t0 < 2.0) {
            in->brake = 1.0f;
            return 1;
        }
        race_test_grid_put(grid_slot - 1);
        g_in_pits = 0;
        g_garage4 = 0;
        g_pit_mark = 0;
        g_left_garage = 1;
        phys_set_pit_lane(0);
        hint = -1;
        glview_log("mppilot: the car put on its grid slot");
        return 1;
    }
    wp = track_nearest_wp(g_pos, hint, 0);
    if (wp < 0 || !track_line(wp, &p)) return 1;
    hint = wp;
    /* The line ahead (its dry points): the point to steer at, 12 m and 0.7 s of the speed ahead; and the speed the
       curvature allows over 300 m (the turn through three points 8 m apart, 10 m/s2 sideways), less what braking at
       7 m/s2 gains before each of them. */
    look = 12.0f + 0.7f * v;
    target = vmax_kmh / 3.6f;
    {
        float px[64], pz[64], pd[64], aim = -1.0f;
        int m = 0;
        q = p;
        px[0] = q.x - q.px * q.dry;
        pz[0] = q.z - q.pz * q.dry;
        pd[0] = 0;
        d[0] = q.x - q.px * q.dry, d[1] = q.y - q.py * q.dry, d[2] = q.z - q.pz * q.dry;
        for (n = 0, k = wp; n < 600 && dist < 300.0f; n++) {
            TrackPoint r;
            float rx, rz;
            if (q.next < 0 || !track_line(q.next, &r)) break;
            dist += sqrtf((r.x - q.x) * (r.x - q.x) + (r.y - q.y) * (r.y - q.y) + (r.z - q.z) * (r.z - q.z));
            k = q.next;
            q = r;
            rx = q.x - q.px * q.dry;
            rz = q.z - q.pz * q.dry;
            if (aim < 0 && dist >= look) {
                aim = dist;
                d[0] = rx, d[1] = q.y - q.py * q.dry, d[2] = rz;
            }
            if (m < 63 && (rx - px[m]) * (rx - px[m]) + (rz - pz[m]) * (rz - pz[m]) >= 64.0f) {
                m++;
                px[m] = rx, pz[m] = rz, pd[m] = dist;
            }
        }
        (void)k;
        for (n = 1; n + 1 <= m; n++) {
            float ux = px[n] - px[n - 1], uz = pz[n] - pz[n - 1], wx = px[n + 1 <= m ? n + 1 : n] - px[n], wz = pz[n + 1 <= m ? n + 1 : n] - pz[n];
            float lu = sqrtf(ux * ux + uz * uz), lw = sqrtf(wx * wx + wz * wz), sx = ux + wx, sz = uz + wz, ls = sqrtf(sx * sx + sz * sz);
            float cr = fabsf(ux * wz - uz * wx), kap, vc;
            if (n + 1 > m || lu < 1.0f || lw < 1.0f || ls < 1.0f) continue;
            kap = 2.0f * cr / (lu * lw * ls);
            if (kap < 1.0e-4f) continue;
            vc = sqrtf(10.0f / kap);
            vc = sqrtf(vc * vc + 2.0f * 7.0f * pd[n]);
            if (vc < target) target = vc;
        }
        g_pilot_m = m;
        d[0] -= g_pos[0];
        d[1] -= g_pos[1];
        d[2] -= g_pos[2];
    }
    lx = g_rot[0] * d[0] + g_rot[1] * d[1] + g_rot[2] * d[2];
    lz = g_rot[6] * d[0] + g_rot[7] * d[1] + g_rot[8] * d[2];
    look = sqrtf(lx * lx + lz * lz);
    if (look < 1.0f) look = 1.0f;
    /* Pursuit: the curvature 2 lx / L^2 through a wheelbase of about 3 m and a lock of about 0.3 rad (+x the car's left). */
    in->steer = sim_fmaxf(-1.0f, sim_fminf(1.0f, -20.0f * lx / (look * look)));
    if (g_in_pits) target = sim_fminf(target, 50.0f / 3.6f);
    if (v < target) in->throttle = sim_fmaxf(0.0f, sim_fminf(1.0f, 0.3f + 0.4f * (target - v)));
    else if (v > target + 1.0f) in->brake = sim_fmaxf(0.0f, sim_fminf(1.0f, 0.25f * (v - target)));
    g = phys_gear();
    rpm = phys_rpm();
    lim = phys_rev_limit();
    if (rpm < 0.7f * phys_idle_rpm() && v < 3.0f) {
        /* The engine not running yet (the driver's starter turns it only in neutral, spec_freins_moteur 2.6). */
        if (g != 0) in->select_gear = 0;
        in->throttle = 0;
        last_shift = g_clock;
    } else if (g_clock - last_shift > 0.3 || g_clock < last_shift) {
        if (g < 1) {
            in->select_gear = 1;
            last_shift = g_clock;
        } else if (g < phys_gear_count() && rpm > 0.93f * lim && v * 3.6f > 15.0f * (float)g) {
            in->shift = 1;
            last_shift = g_clock;
        } else if (g > 1 && rpm < 0.5f * lim) {
            in->shift = -1;
            last_shift = g_clock;
        }
    }
    if (g_clock >= next_log || g_clock < next_log - 2.0) {
        char line[200];
        next_log = g_clock + 1.0;
        snprintf(line, sizeof(line), "mppilot: t %.2f wp %d (line %d points) %.1f km/h (target %.1f) gear %d rpm %.0f steer %.2f throttle %.2f brake %.2f%s",
                 g_clock, wp, g_pilot_m, (double)(v * 3.6f), (double)(target * 3.6f), g, (double)rpm, (double)in->steer, (double)in->throttle, (double)in->brake,
                 g_in_pits ? " (pit lane)" : "");
        glview_log(line);
    }
    return 1;
}

void race_net_rules(int must_stop, int forced_view) {
    g_net_must_stop = must_stop != 0;
    g_net_forced_view = forced_view < 0 ? 0 : forced_view > 4 ? 4 : forced_view;
}

void race_net_garage(int pit, int spot) {
    if (!g_active || g_no_player) return;
    ai_set_garage(-1, pit, spot);
    if (!g_driving && !g_rp_replay_mode) {
        to_start();
        return;
    }
    g_spawn_pit = pit;
    g_spawn_spot = spot;
}

/* The server's weather on a client (spec_multijoueur 9.1: the game's class 1 subtypes 4 and 5 go through the same queue
   as the network's events and a client applies them as a playback does, spec_replay 10.1, 10.6). The setup: the server
   session's weather seed, Weather mode, start and scale (the port's Variable weather, its storms and its sky are drawn
   from the seed: the same on both machines at the same weather time), the mode 4 file drawn again from the server's
   seed, and the clouds' maps the server drew; the session's weather starts again with them. The state: the server's
   weather as the game packs it, which this machine's own update then follows (clouds, rain, both wetnesses, air,
   track, the parc ferme's flag). */
void race_net_weather(unsigned seed, int mode, unsigned m4_seed, double start, float scale, const char *cloud_s, const char *cloud_r) {
    if (!g_active || g_rp_replay_mode || !g_session_count) return;
    if (mode == 4 && m4_seed && m4_seed != wfx_mode4_seed()) wfx_mode4_again(m4_seed);
    g_net_wx.on = 1;
    g_net_wx.mode = mode;
    g_net_wx.seed = seed;
    g_net_wx.start = start;
    g_net_wx.scale = scale;
    weather_session_restart();
    if (cloud_s && cloud_r && (cloud_s[0] || cloud_r[0])) track_cloud_maps_set(cloud_s, cloud_r);
}

void race_net_weather_state(const unsigned char state[14]) {
    if (!g_active || g_rp_replay_mode) return;
    weather_net_state(state);
    weather_push();
}

/* The server's session weather for its clients (net.c): the seed, the mode, the start, the scale. */
void race_net_weather_setup(unsigned *seed, int *mode, double *start, float *scale) {
    *seed = weather_seed();
    *mode = g_wx_asked;
    *start = weather_start();
    *scale = weather_scale();
}

/* The race's grid as the cars' ids in their order (the player -1, else the AI index) and its edit by the server (Edit
   Grid, /editgrid): the places are those the start's procedure puts the cars on (ai_set_grid; the AI cars' numbers). */
int race_grid_order(int *id, int cap) {
    int place[GAME_SLOTS + 1], who[GAME_SLOTS + 1], n = 0, i, k;
    if (!g_active) return 0;
    place[n] = g_weekend.grid_slot;
    who[n++] = -1;
    for (i = 0; i < ai_count() && n < GAME_SLOTS; i++) {
        int g = ai_grid_number(i);
        if (!ai_present(i) || g <= 0) continue;
        place[n] = g - 1;
        who[n++] = i;
    }
    for (i = 1; i < n; i++) {
        int p0 = place[i], w0 = who[i];
        for (k = i; k > 0 && place[k - 1] > p0; k--) {
            place[k] = place[k - 1];
            who[k] = who[k - 1];
        }
        place[k] = p0;
        who[k] = w0;
    }
    for (i = 0; i < n && i < cap; i++) id[i] = who[i];
    return n < cap ? n : cap;
}

void race_grid_set(const int *id, int n) {
    int slots = 1 + ai_entries(), map[slots + 1], i;
    if (!g_active || n <= 0) return;
    for (i = 0; i <= slots; i++) map[i] = -1;
    for (i = 0; i < n; i++) {
        if (id[i] < 0) {
            map[0] = i;
            g_weekend.grid_slot = i;
        } else if (id[i] < ai_count()) {
            int v = ai_slot(id[i]);
            if (v > 0 && v < slots) map[v] = i;
            ai_set_grid_number(id[i], i + 1);
        }
    }
    ai_set_grid(map, slots);
    if (race_session_is_race() && !g_race_started &&
        (g_start_mode == START_FORMATION || g_start_mode == START_ROLLING || g_start_mode == START_FAST_ROLLING))
        ai_files_load(g_start_mode == START_FORMATION ? 1 : 2, formation_vf(), race_pit_vp(), g_weekend.grid_slot);
}

int race_player_status(int *why, float *finish_t) {
    if (why) *why = g_dnf_why;
    if (finish_t) *finish_t = g_finish_t;
    return g_active ? g_finish_status : 0;
}

/* A penalty given or taken off the player's car by the server (/addpenalty, /subpenalty: the game's sub_4673F0 and
   sub_4678E0 on the car's record, spec_multijoueur 4.3): type 0 stop/go of secs, 1 drive-through, 2 longest line; taken
   off, 3 every one. */
void race_net_penalty(int add, int type, int secs) {
    int k, i;
    if (!g_active || !g_session_count) return;
    if (add) {
        if (type >= PEN_STOP_GO && type <= PEN_LONGEST_LINE) give_penalty("", type, type == PEN_STOP_GO ? secs : 0, 0);
        return;
    }
    for (k = 0; k < g_pen_n;) {
        if (type == 3 || g_pen[k].type == type) {
            for (i = k; i < g_pen_n - 1; i++) g_pen[i] = g_pen[i + 1];
            g_pen_n--;
            pen_log("penalty removed by the administrator");
            if (type != 3) break;
        } else {
            k++;
        }
    }
    stopgo_line();
}

/* Laps added to or taken from the player's car (/changelaps, -10..10: the game's class 2 subtype 7). */
void race_net_laps(int delta) {
    if (!g_active || delta < -10 || delta > 10) return;
    g_lap += delta;
    if (g_lap < 0) g_lap = 0;
}

/* The session of that kind begun (a multiplayer client following the server's change, its "Next session" or a restart,
   class 3 subtypes 0 and 44: sub_529880 sends every machine back to its monitor and the session changes; the server's
   /restartwarmup): the session closed (results, replay) and that one started again from its beginning. 0 when the
   weekend has no such session. */
int race_goto_session(int kind) {
    int i;
    if (!g_active || g_rp_replay_mode || !g_session_count) return 0;
    for (i = 0; i < g_session_count && g_sessions[i].kind != kind; i++) {
    }
    if (i == g_session_count) return 0;
    sim_exclusive("multiplayer session");
    session_close();
    if (g_driving) {
        g_driving = 0;
        g_eye_valid = 0;
        g_view_valid = 0;
        sound_car_mode(SOUND_CAR_MONITOR);
    }
    g_exit_menu = 0;
    g_next_how = i == g_session ? 1 : 0;
    start_session(i);
    return 1;
}

/* The multiplayer's administrator (spec_multijoueur 4.3, sub_48A810): /throwyellow, with Flag Rules 2 in a race under
   way, the full-course caution pending (its laps the number given when over 1); /clearyellow (laps -1) the caution's
   laps back to 2. 1 done. */
int race_net_throw_yellow(int laps) {
    if (!g_active || !race_session_is_race()) return 0;
    if (laps < 0) {
        if (g_yel == YEL_PENDING) g_yel_thrown = 2;
        else if (g_yel != YEL_NONE) g_yel_n = 2;
        return 1;
    }
    if (flag_rules() != 2 || !g_green || g_yel != YEL_NONE || g_checkered || ai_checkered()) return 0;
    caution_start();
    g_yel_thrown = laps > 1 ? laps : 0;
    return 1;
}

/* /racelength: the race's laps and minutes (0 none) for the weekend's race (its clients take them with the race
   control). */
void race_net_race_length(int laps, float minutes) {
    Session *r;
    if (!g_active || !g_session_count) return;
    r = &g_sessions[g_session_count - 1];
    if (r->kind != SES_RACE) return;
    r->laps = laps < 0 ? 0 : laps > 1500 ? 1500 : laps;
    r->seconds = minutes > 0 ? (minutes < 1440 ? minutes : 1440) * 60.0f : 0;
}

float race_net_race_minutes(void) {
    if (!g_active || !g_session_count || g_sessions[g_session_count - 1].kind != SES_RACE) return 0;
    return g_sessions[g_session_count - 1].seconds / 60.0f;
}

int race_start_begun(void) {
    return g_active && race_session_is_race() && g_race_started;
}
