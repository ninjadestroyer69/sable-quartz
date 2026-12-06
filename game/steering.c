/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The steering wheel's rotation and the power steering of the player's car (steering.h). */
#include "steering.h"

#include "common.h"
#include "controls.h"
#include "ffb.h"
#include "fsutil.h"
#include "modfs.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "settings.h"
#include "steerfile.h"
#include "vehrefs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct {
    int loaded;
    float rotation; /* the car's (degrees), 0: none, the player's Steering Wheel Range */
    int rot_src;
    int ps;
    float ps_assist, ps_speed;
    int ps_src;
    char equivalent[120]; /* the pack's real car, "" none */
} g_car;
static void (*g_log)(const char *line);

void steering_set_log(void (*fn)(const char *line)) {
    g_log = fn;
}

static int on(void) {
    return port_on(PORT_STEERING_PER_CAR);
}

/* The controller file's Steering Wheel Range, as the game holds it (spec_cameras 5.1.3: 270 by default, 90..1440). */
static float range_key(void) {
    float r = settings_value("Steering Wheel Range", 270.0f);
    if (!(r > 0)) r = 270.0f;
    return r < 90.0f ? 90.0f : r > 1440.0f ? 1440.0f : r;
}

float steering_wheel_rotation(void) {
    float m = ffb_measured_rotation();
    return m > 0 ? m : range_key();
}

/* The controller file's force feedback type: 3 the game's rumble pad ("Game Pad"; spec_pc_entrees 5.2). */
static int game_pad_type(void) {
    return (int)settings_value("FFB Device Type", 0.0f) == 3;
}

int steering_real_wheel(void) {
    if (!controls_steer_one_axis()) return 0;
    return !game_pad_type() || ffb_measured_rotation() > 0;
}

float steering_rotation(void) {
    float hw = steering_wheel_rotation(), r;
    if (!on() || !g_car.loaded) return hw;
    r = g_car.rotation > 0 ? g_car.rotation : range_key();
    /* no real wheel: nothing bounds the car's own (the stick or the keys are the whole lock) */
    if (!steering_real_wheel()) return r;
    return r < hw ? r : hw;
}

float steering_drawn_rotation(void) {
    if (!on() || !g_car.loaded) return range_key();
    return steering_rotation();
}

float steering_scale(void) {
    float r;
    if (!on() || !g_car.loaded || !steering_real_wheel()) return 1.0f;
    r = steering_rotation();
    return r > 0 ? steering_wheel_rotation() / r : 1.0f;
}

int steering_power(float *assist, float *speed_half) {
    int yes = on() && g_car.loaded && g_car.ps > 0;
    if (assist) *assist = yes ? g_car.ps_assist : 0;
    if (speed_half) *speed_half = yes ? g_car.ps_speed : 0;
    return yes;
}

void steering_reset(void) {
    memset(&g_car, 0, sizeof(g_car));
}

/* path under the folder root (no case, either slash), 0 when it is not under it. */
static const char *under(const char *path, const char *root) {
    size_t n = strlen(root), i;
    if (!n) return 0;
    for (i = 0; i < n; i++) {
        char a = path[i], b = root[i];
        if (!a) return 0;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    if (path[n] != '/' && path[n] != '\\') return 0;
    return path + n + 1;
}

static char *text_of(const char *path) {
    uint8_t *d = 0;
    size_t n = 0;
    char *t;
    if (!read_file(path, &d, &n) || !d) return 0;
    t = realloc(d, n + 1);
    if (!t) {
        free(d);
        return 0;
    }
    t[n] = 0;
    return t;
}

/* The modder's file beside the car: <HDV name>.steering.ini in the HDV's folder, else steering.ini there or in the
   nearest parent up to VehiclesDir. 1 read into f, its path in where. */
static int modder_file(const char *hdv_path, const char *vabs, SteerFile *f, char *where, size_t cap) {
    char dir[PATH_CAP], name[PATH_CAP], path[PATH_CAP], *dot;
    const char *base;
    int first = 1;
    parent_of(hdv_path, dir, sizeof(dir));
    base = strrchr(hdv_path, '/');
    if (!base || (strrchr(hdv_path, '\\') && strrchr(hdv_path, '\\') > base)) base = strrchr(hdv_path, '\\');
    str_copy(name, sizeof(name), base ? base + 1 : hdv_path);
    dot = strrchr(name, '.');
    if (dot) *dot = 0;
    if (strlen(name) + 16 < sizeof(name)) strcat(name, ".steering.ini");
    for (;;) {
        char *t;
        if ((first && find_ci(dir, name, path, sizeof(path))) || find_ci(dir, "steering.ini", path, sizeof(path))) {
            if ((t = text_of(path)) != 0) {
                steer_file_parse(t, f);
                free(t);
                str_copy(where, cap, path);
                return 1;
            }
        }
        first = 0;
        /* up to VehiclesDir included */
        if (!vabs[0] || !under(dir, vabs)) break;
        parent_of(dir, path, sizeof(path));
        if (!path[0] || !strcmp(path, dir)) break;
        str_copy(dir, sizeof(dir), path);
    }
    return 0;
}

/* The steering pack's file for a car of the game itself (steerfile.h): its HDV a file under the game's
   GameData/Vehicles, not a mod archive's (a mod's car at the same path is not the game's car); the file at the same path
   in plat_steering_pack_dir. 1 read into f, its path in where. */
static int pack_file(const char *hdv_path, SteerFile *f, char *where, size_t cap) {
    char base[PATH_CAP], name[PATH_CAP], path[PATH_CAP], *t;
    const char *dir = plat_steering_pack_dir(), *rel = 0, *root;
    int i;
    if (!dir[0]) return 0;
    for (i = 0; !rel && (root = plat_game_root(i)) != 0; i++) {
        size_t n = strlen(root);
        while (n && (root[n - 1] == '/' || root[n - 1] == '\\')) n--;
        snprintf(base, sizeof(base), "%.*s/" STEER_PACK_VEHICLES, (int)n, root);
        rel = under(hdv_path, base);
    }
    if (!rel || modfs_from_archive(hdv_path)) return 0;
    steer_pack_name(rel, name, sizeof(name));
    if (!name[0]) return 0;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (!(t = text_of(path))) return 0;
    steer_file_parse(t, f);
    free(t);
    str_copy(where, cap, path);
    return 1;
}

static const char *src_text(int s) {
    switch (s) {
    case STEER_SRC_PLAYER: return "the player's (launcher)";
    case STEER_SRC_MODDER: return "the modder's file";
    case STEER_SRC_PACK: return "the steering pack";
    case STEER_SRC_HDV: return "the HDV's comment";
    default: return "Steering Wheel Range (the game's)";
    }
}

void steering_car(void) {
    const char *hdv = phys_hdv_path(), *vabs = vref_vehicles_dir(), *rel;
    char line[PATH_CAP * 2 + 200], ppath[PATH_CAP], fname[PATH_CAP], where[PATH_CAP] = "", what[400] = "", pwhere[PATH_CAP] = "";
    SteerFile pf, mf, kf;
    int have_p = 0, have_m = 0, have_k = 0;
    char *t;
    steering_reset();
    if (!on() || !hdv || !hdv[0]) return;
    g_car.loaded = 1;
    rel = under(hdv, vabs);
    if (!rel) rel = hdv;
    /* the player's: the launcher's file for this HDV. The launcher keys every car of the copy by its path under the
       game's GameData/Vehicles (its scan of the whole copy); an rFm may name its own VehiclesDir (the Shift Street mod's,
       its folder under it), and the path under the mod's VehiclesDir leaves that folder out: the launcher's key first,
       then the mod's */
    {
        char base[PATH_CAP];
        const char *keys[2] = {0, rel}, *root;
        int r, k;
        for (r = 0; !keys[0] && (root = plat_game_root(r)) != 0; r++) {
            size_t n = strlen(root);
            while (n && (root[n - 1] == '/' || root[n - 1] == '\\')) n--;
            snprintf(base, sizeof(base), "%.*s/" STEER_PACK_VEHICLES, (int)n, root);
            keys[0] = under(hdv, base);
        }
        for (k = 0; k < 2 && !have_p; k++) {
            if (!keys[k] || (k == 1 && keys[0] && !strcasecmp(keys[0], keys[1]))) continue;
            steer_file_name(keys[k], fname, sizeof(fname));
            snprintf(ppath, sizeof(ppath), "%s/%s", plat_steering_dir(), fname);
            if (plat_steering_dir()[0] && (t = text_of(ppath)) != 0) {
                steer_file_parse(t, &pf);
                free(t);
                {
                    /* its HDV= must be this one */
                    char a[PATH_CAP], b[PATH_CAP];
                    size_t i;
                    str_copy(a, sizeof(a), pf.hdv);
                    str_copy(b, sizeof(b), keys[k]);
                    for (i = 0; a[i]; i++) a[i] = a[i] == '/' ? '\\' : a[i];
                    for (i = 0; b[i]; i++) b[i] = b[i] == '/' ? '\\' : b[i];
                    have_p = strcasecmp(a, b) == 0;
                }
            }
        }
    }
    have_m = modder_file(hdv, vabs, &mf, where, sizeof(where));
    have_k = pack_file(hdv, &kf, pwhere, sizeof(pwhere));
    /* the rotation: the player's when he set it, else the modder's, the pack's (a car of the game: the real car it
       stands for), the HDV's words, the game's */
    if (have_p && pf.rot_src == STEER_SRC_PLAYER && pf.rotation > 0) {
        g_car.rotation = pf.rotation;
        g_car.rot_src = STEER_SRC_PLAYER;
    } else if (have_m && mf.rotation > 0) {
        g_car.rotation = mf.rotation;
        g_car.rot_src = STEER_SRC_MODDER;
    } else if (have_k && kf.rotation > 0) {
        g_car.rotation = kf.rotation;
        g_car.rot_src = STEER_SRC_PACK;
    } else if ((t = text_of(hdv)) != 0) {
        float r, lock;
        if (steer_hdv_rotation(t, &r, &lock, what, sizeof(what))) {
            g_car.rotation = r;
            g_car.rot_src = STEER_SRC_HDV;
        }
        free(t);
    }
    if (!g_car.rot_src) g_car.rot_src = STEER_SRC_GAME;
    /* the power steering: the player's when he set it, else the modder's, the pack's; none by default (no HDV
       describes one) */
    if (have_p && pf.ps_src == STEER_SRC_PLAYER && pf.ps >= 0) {
        g_car.ps = pf.ps;
        g_car.ps_assist = pf.ps_assist;
        g_car.ps_speed = pf.ps_speed;
        g_car.ps_src = STEER_SRC_PLAYER;
    } else if (have_m && mf.ps >= 0) {
        g_car.ps = mf.ps;
        g_car.ps_assist = mf.ps_assist;
        g_car.ps_speed = mf.ps_speed;
        g_car.ps_src = STEER_SRC_MODDER;
    } else if (have_k && kf.ps >= 0) {
        g_car.ps = kf.ps;
        g_car.ps_assist = kf.ps_assist;
        g_car.ps_speed = kf.ps_speed;
        g_car.ps_src = STEER_SRC_PACK;
    }
    if (have_k) str_copy(g_car.equivalent, sizeof(g_car.equivalent), kf.equivalent);
    if (g_car.ps > 0) {
        if (g_car.ps_assist < 0) g_car.ps_assist = STEER_PS_ASSIST_DEF;
        if (g_car.ps_speed < 0) g_car.ps_speed = 0;
    }
    if (g_log) {
        float hw = steering_wheel_rotation();
        if (steering_real_wheel())
            snprintf(line, sizeof(line),
                     "steering: %s: the car's rotation %.0f deg (%s%s%s), the wheel's %.0f deg (%s): driven at %.0f deg, the axis x %.2f%s; "
                     "power steering %s",
                     rel, g_car.rotation > 0 ? g_car.rotation : range_key(), src_text(g_car.rot_src), what[0] ? ", " : "", what, hw,
                     ffb_measured_rotation() > 0 ? "the calibration's" : "Steering Wheel Range", steering_rotation(), steering_scale(),
                     g_car.rotation > hw ? " (more than the wheel's: the wheel's)" : "", g_car.ps > 0 ? "on" : "off");
        else
            snprintf(line, sizeof(line),
                     "steering: %s: the car's rotation %.0f deg (%s%s%s), no steering wheel (%s): driven and drawn at %.0f deg, the axis x "
                     "%.2f; power steering %s",
                     rel, g_car.rotation > 0 ? g_car.rotation : range_key(), src_text(g_car.rot_src), what[0] ? ", " : "", what,
                     !controls_steer_one_axis() ? "the steering not one axis of a controller" : "FFB Device Type 3, a pad", steering_rotation(),
                     steering_scale(), g_car.ps > 0 ? "on" : "off");
        g_log(line);
        if (g_car.ps > 0) {
            char sp[64];
            if (g_car.ps_speed > 0) snprintf(sp, sizeof(sp), "half at %.0f km/h", g_car.ps_speed);
            else str_copy(sp, sizeof(sp), "at every speed");
            snprintf(line, sizeof(line), "steering: power steering: %.0f %% of the effort at the car's reference torque, %s (%s)",
                     100.0f * g_car.ps_assist, sp, src_text(g_car.ps_src));
            g_log(line);
        }
        if (have_m) {
            snprintf(line, sizeof(line), "steering: the modder's file %s", where);
            g_log(line);
        }
        if (have_k) {
            snprintf(line, sizeof(line), "steering: the steering pack's file %s (%s)", pwhere,
                     g_car.equivalent[0] ? g_car.equivalent : "no single real car identified");
            g_log(line);
        }
    }
}
