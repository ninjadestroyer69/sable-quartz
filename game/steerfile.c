/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The steering of one car: its file's text, the HDV's own words, the power steering's boost (steerfile.h). */
#include "steerfile.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_str(char *out, size_t cap, const char *s, size_t n) {
    if (!cap) return;
    if (n >= cap) n = cap - 1;
    memcpy(out, s, n);
    out[n] = 0;
}

static int key_eq(const char *a, size_t n, const char *b) {
    size_t i;
    if (strlen(b) != n) return 0;
    for (i = 0; i < n; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    }
    return 1;
}

static int src_of(const char *v) {
    if (!strncmp(v, "player", 6)) return STEER_SRC_PLAYER;
    if (!strncmp(v, "modder", 6)) return STEER_SRC_MODDER;
    if (!strncmp(v, "hdv", 3)) return STEER_SRC_HDV;
    if (!strncmp(v, "game", 4)) return STEER_SRC_GAME;
    if (!strncmp(v, "pack", 4)) return STEER_SRC_PACK;
    return STEER_SRC_NONE;
}

static int conf_of(const char *v) {
    if (!strncmp(v, "close", 5)) return STEER_CONF_CLOSE;
    if (!strncmp(v, "categ", 5)) return STEER_CONF_CATEGORY;
    if (!strncmp(v, "car", 3)) return STEER_CONF_CAR;
    return STEER_CONF_NONE;
}

static const char *src_name(int s) {
    switch (s) {
    case STEER_SRC_PLAYER: return "player";
    case STEER_SRC_MODDER: return "modder";
    case STEER_SRC_HDV: return "hdv";
    case STEER_SRC_GAME: return "game";
    case STEER_SRC_PACK: return "pack";
    default: return "none";
    }
}

void steer_file_parse(const char *text, SteerFile *f) {
    const char *p = text;
    memset(f, 0, sizeof(*f));
    f->ps = -1;
    f->ps_assist = -1.0f;
    f->ps_speed = -1.0f;
    while (p && *p) {
        const char *e = p, *eq, *ke, *vs, *ve;
        while (*e && *e != '\n' && *e != '\r') e++;
        eq = memchr(p, '=', (size_t)(e - p));
        if (eq) {
            const char *ks = p;
            char v[300];
            while (ks < eq && (*ks == ' ' || *ks == '\t')) ks++;
            ke = eq;
            while (ke > ks && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
            vs = eq + 1;
            while (vs < e && (*vs == ' ' || *vs == '\t' || *vs == '"')) vs++;
            ve = vs;
            /* the value ends at a comment */
            while (ve < e && *ve != ';' && !(ve[0] == '/' && ve + 1 < e && ve[1] == '/')) ve++;
            while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t' || ve[-1] == '"')) ve--;
            copy_str(v, sizeof(v), vs, (size_t)(ve - vs));
            if (ks < ke && *ks != ';' && *ks != '/') {
                size_t n = (size_t)(ke - ks);
                if (key_eq(ks, n, "Rotation")) f->rotation = (float)atof(v);
                else if (key_eq(ks, n, "PowerSteering")) f->ps = atoi(v) != 0;
                else if (key_eq(ks, n, "PowerSteeringAssist")) f->ps_assist = (float)atof(v);
                else if (key_eq(ks, n, "PowerSteeringSpeed")) f->ps_speed = (float)atof(v);
                else if (key_eq(ks, n, "RotationSource")) f->rot_src = src_of(v);
                else if (key_eq(ks, n, "PowerSteeringSource")) f->ps_src = src_of(v);
                else if (key_eq(ks, n, "HDV")) copy_str(f->hdv, sizeof(f->hdv), v, strlen(v));
                else if (key_eq(ks, n, "Vehicle")) copy_str(f->vehicle, sizeof(f->vehicle), v, strlen(v));
                else if (key_eq(ks, n, "Name")) copy_str(f->name, sizeof(f->name), v, strlen(v));
                else if (key_eq(ks, n, "Date")) copy_str(f->date, sizeof(f->date), v, strlen(v));
                else if (key_eq(ks, n, "Equivalent")) copy_str(f->equivalent, sizeof(f->equivalent), v, strlen(v));
                else if (key_eq(ks, n, "Category")) copy_str(f->category, sizeof(f->category), v, strlen(v));
                else if (key_eq(ks, n, "RotationConfidence")) f->rot_conf = conf_of(v);
                else if (key_eq(ks, n, "PowerSteeringConfidence")) f->ps_conf = conf_of(v);
            }
        }
        p = e;
        while (*p == '\n' || *p == '\r') p++;
    }
    if (!(f->rotation >= STEER_ROT_MIN)) f->rotation = 0;
    if (f->rotation > STEER_ROT_MAX) f->rotation = STEER_ROT_MAX;
    if (f->ps_assist > STEER_PS_ASSIST_MAX) f->ps_assist = STEER_PS_ASSIST_MAX;
    if (f->ps_speed > 1000.0f) f->ps_speed = 1000.0f;
}

size_t steer_file_text(const SteerFile *f, char *out, size_t cap) {
    int n = snprintf(out, cap,
                     "; Open-rFactor: the steering of one car (docs/MODDING_STEERING.md). Written by the launcher's\r\n"
                     "; \"Steering per car\"; the port reads it for the HDV below only.\r\n"
                     "[Steering]\r\n"
                     "HDV=%s\r\n"
                     "Vehicle=%s\r\n"
                     "Name=%s\r\n"
                     "Rotation=%.0f ; the steering wheel's rotation, degrees lock to lock (0: the player's Steering Wheel Range)\r\n"
                     "RotationSource=%s ; player, modder, pack (the real car), hdv (its comment) or game (Steering Wheel Range)\r\n"
                     "PowerSteering=%d ; 1 a power steering, 0 none\r\n"
                     "PowerSteeringAssist=%.2f ; the share of the effort it takes at the car's reference torque (0 to 0.9)\r\n"
                     "PowerSteeringSpeed=%.0f ; km/h at which that share halves (0: the same at every speed)\r\n"
                     "PowerSteeringSource=%s\r\n"
                     "Date=%s\r\n",
                     f->hdv, f->vehicle, f->name, f->rotation, src_name(f->rot_src), f->ps > 0 ? 1 : 0,
                     f->ps_assist >= 0 ? f->ps_assist : STEER_PS_ASSIST_DEF, f->ps_speed >= 0 ? f->ps_speed : 0.0f,
                     src_name(f->ps_src), f->date);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

void steer_file_name(const char *hdv_rel, char *out, size_t cap) {
    size_t o = 0;
    const char *s = hdv_rel, *dot = strrchr(hdv_rel, '.');
    while (*s == '\\' || *s == '/') s++;
    for (; *s && (!dot || s < dot) && o + 5 < cap; s++) {
        char c = *s;
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
        out[o++] = c;
    }
    if (cap) {
        out[o] = 0;
        if (o + 5 <= cap) memcpy(out + o, ".ini", 5);
    }
}

void steer_pack_name(const char *hdv_rel, char *out, size_t cap) {
    static const char ext[] = ".steering.ini";
    const char *s = hdv_rel, *dot = strrchr(hdv_rel, '.'), *slash = strrchr(hdv_rel, '/'), *back = strrchr(hdv_rel, '\\');
    size_t o = 0;
    if (cap) out[0] = 0;
    while (*s == '\\' || *s == '/') s++;
    if (strstr(s, "..") || strchr(s, ':')) return;
    if (dot && ((slash && dot < slash) || (back && dot < back))) dot = 0;
    for (; *s && (!dot || s < dot); s++) {
        char c = *s == '\\' ? '/' : *s;
        if (c == '/' && o && out[o - 1] == '/') continue;
        if (o + sizeof(ext) >= cap) {
            if (cap) out[0] = 0;
            return;
        }
        out[o++] = c;
    }
    if (o + sizeof(ext) > cap) {
        if (cap) out[0] = 0;
        return;
    }
    memcpy(out + o, ext, sizeof(ext));
}

/* The value of key in the [CONTROLS] section (the first one), its comment after "//" into comment. 1 found. */
static int controls_line(const char *t, const char *key, char *val, size_t vcap, char *comment, size_t ccap) {
    const char *p = t;
    int in_controls = 0;
    if (val && vcap) val[0] = 0;
    if (comment && ccap) comment[0] = 0;
    while (*p) {
        const char *e = p, *s = p;
        while (*e && *e != '\n' && *e != '\r') e++;
        while (s < e && (*s == ' ' || *s == '\t')) s++;
        if (*s == '[') {
            const char *c = s + 1;
            while (c < e && *c == ' ') c++;
            in_controls = (size_t)(e - c) >= 8 && key_eq(c, 8, "CONTROLS");
        } else if (in_controls) {
            size_t kl = strlen(key);
            if ((size_t)(e - s) > kl && key_eq(s, kl, key)) {
                const char *q = s + kl, *cm;
                while (q < e && (*q == ' ' || *q == '\t')) q++;
                if (q < e && *q == '=') {
                    q++;
                    cm = q;
                    while (cm + 1 < e && !(cm[0] == '/' && cm[1] == '/')) cm++;
                    if (!(cm + 1 < e)) cm = e;
                    copy_str(val, vcap, q, (size_t)(cm - q));
                    if (cm < e) copy_str(comment, ccap, cm + 2, (size_t)(e - cm - 2));
                    return 1;
                }
            }
        }
        p = e;
        while (*p == '\n' || *p == '\r') p++;
    }
    return 0;
}

float steer_hdv_lock(const char *t) {
    char v[200], c[8];
    float lo = 0, step = 0, cnt = 0, set;
    if (!controls_line(t, "SteerLockRange", v, sizeof(v), c, sizeof(c))) return 0;
    {
        const char *p = strchr(v, '(');
        if (!p || sscanf(p + 1, "%f , %f , %f", &lo, &step, &cnt) != 3) return 0;
    }
    if (!controls_line(t, "SteerLockSetting", v, sizeof(v), c, sizeof(c))) return 0;
    set = (float)atof(v);
    if (set < 0) set = 0;
    if (cnt >= 1 && set > cnt - 1) set = cnt - 1;
    return lo + step * set;
}

/* Lower case, for the words. */
static void lower(char *s) {
    for (; *s; s++) *s = (char)tolower((unsigned char)*s);
}

/* The numbers of a comment: each with what follows it (a unit "deg", "degree(s)", "°") and the words around. */
static int comment_rotation(const char *comment, float *wheel, float *lock) {
    char c[400];
    const char *p;
    *wheel = *lock = 0;
    copy_str(c, sizeof(c), comment, strlen(comment));
    lower(c);
    for (p = c; *p; p++) {
        char *end;
        double x;
        const char *u;
        int degrees;
        if (!isdigit((unsigned char)*p) || (p > c && (isdigit((unsigned char)p[-1]) || p[-1] == '.'))) continue;
        x = strtod(p, &end);
        u = end;
        if (*u == '+') u++;
        while (*u == ' ' || *u == '-') u++;
        degrees = !strncmp(u, "deg", 3) || !strncmp(u, "\xc2\xb0", 2) || !strncmp(u, "\xb0", 1);
        if (!degrees) continue;
        {
            /* the words after the unit (to the next number or the end of the clause) */
            const char *w = u;
            char after[80];
            size_t n = 0;
            while (*w && *w != ',' && *w != ';' && *w != '.' && !isdigit((unsigned char)*w) && n + 1 < sizeof(after)) after[n++] = *w++;
            after[n] = 0;
            if (x >= 180.0 && x <= 3600.0 && (strstr(after, "wheel") || strstr(after, "rotation") || strstr(after, "lock to lock"))) {
                *wheel = (float)x;
            } else if (x > 0 && x <= 90.0) {
                /* a lock: "33 deg lock", or "up to 38.5 degrees" */
                const char *b = p - 1;
                int up_to = 0;
                while (b > c && b[-1] == ' ') b--;
                up_to = b - c >= 5 && !strncmp(b - 5, "up to", 5);
                if (strstr(after, "lock") || up_to) *lock = (float)x;
            }
        }
        p = end - 1;
    }
    return *wheel > 0 && *lock > 0;
}

int steer_hdv_rotation(const char *t, float *rotation, float *lock, char *what, size_t cap) {
    static const char *const keys[2] = {"SteerLockSetting", "SteerLockRange"};
    char v[200], c[400];
    float L = steer_hdv_lock(t), w, l;
    int i;
    *rotation = 0;
    *lock = L;
    if (what && cap) what[0] = 0;
    if (!(L > 0)) return 0;
    for (i = 0; i < 2; i++) {
        if (!controls_line(t, keys[i], v, sizeof(v), c, sizeof(c)) || !c[0]) continue;
        if (comment_rotation(c, &w, &l)) {
            float r = w * L / l;
            if (r < STEER_ROT_MIN || r > STEER_ROT_MAX) continue;
            *rotation = floorf(r + 0.5f);
            if (what && cap) {
                char *s = c, *e;
                while (*s == ' ' || *s == '\t') s++;
                e = s + strlen(s);
                while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
                *e = 0;
                snprintf(what, cap, "%s: \"%s\"", keys[i], s);
            }
            return 1;
        }
    }
    return 0;
}

float steer_assist(float F, float ref, float assist, float speed_half, float v) {
    double a = assist, p, k, T;
    int i;
    if (!(a > 0) || !(ref > 0)) return F;
    if (a > STEER_PS_ASSIST_MAX) a = STEER_PS_ASSIST_MAX;
    if (speed_half > 0) a = a / (1.0 + ((double)v / speed_half) * ((double)v / speed_half));
    if (a < 1e-4) return F;
    p = 1.0 - a;
    k = a / (p * p * p * (double)ref * ref);
    /* k T^3 + T = F: one real root, of F's sign, |T| <= |F|; Newton from the smaller of F and the cube's own root,
       which is past it (the function convex on that side): it comes down to it monotonically */
    T = cbrt((double)F / k);
    if (fabs((double)F) < fabs(T)) T = F;
    for (i = 0; i < 30; i++) {
        double g = k * T * T * T + T - F, dg = 3.0 * k * T * T + 1.0, n = T - g / dg;
        if (fabs(n - T) <= 1e-9 * (fabs(T) + 1e-9)) {
            T = n;
            break;
        }
        T = n;
    }
    return (float)T;
}
