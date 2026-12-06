/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "garage.h"

#include "common.h"
#include "fsutil.h"
#include "glview.h"
#include "lang.h"
#include "physics.h"
#include "plat.h"
#include "settings.h"
#include "ui.h"
#include "upfile.h"
#include "weather.h"

#include <math.h>
#include <stdarg.h>
#include <strings.h>

/* The machine's folders and files go through plat.h; the PC harness (PHYS_HARNESS) has no platform layer and takes
   the C library's. */
#ifndef PHYS_HARNESS
#define MAKE_DIR(p) plat_mkdir(p)
#elif defined(_WIN32)
#include <direct.h>
#define MAKE_DIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MAKE_DIR(p) mkdir(p, 0777)
#endif

/* ---------- the garage object (spec_garage_moniteur 1) ---------- */

#define GEN_N 57
#define WHEEL_K 12
#define SET_N (GEN_N + 4 * WHEEL_K)
#define WIDX(w, k) (GEN_N + WHEEL_K * (w) + (k))
/* The gears past the seventh (the engine's extension, manual "More than seven forward gears (an extension of the
   engine)"): the game's object holds seven gears (No. 46 to 52); the port's holds gears 8 to PHYS_GEARS_MAX after the
   game's 105 settings, gear 8 at G_GEAR8. */
#define G_GEAR8 SET_N
#define SET_ALL (SET_N + PHYS_GEARS_MAX - 7)
#define GAR_PI 3.14159265358979323846

enum {
    G_FUEL = 0, G_FCOMP = 1, G_RCOMP = 2, G_CGRIGHT = 3, G_CGREAR = 4, G_WEDGE = 5, G_FARB = 6, G_RARB = 7, G_FTOE = 8,
    G_RTOE = 9, G_LFLARE = 10, G_RFLARE = 11, G_LCASTER = 12, G_RCASTER = 13, G_LTRACK = 14, G_RTRACK = 15, G_F3RD = 16,
    G_R3RD = 22, G_FW = 28, G_RW = 29, G_RADIATOR = 30, G_DUCT = 31, G_BIAS = 32, G_BPRESS = 33, G_HBPRESS = 34,
    G_STEER = 35, G_PUMP = 36, G_POWER = 37, G_COAST = 38, G_PRELOAD = 39, G_SPLIT = 40, G_REV = 41, G_BOOST = 42,
    G_EBMAP = 43, G_FINAL = 44, G_REVERSE = 45, G_GEAR1 = 46, G_STOPS = 53, G_STOP1 = 54,
};
/* third spring offsets from G_F3RD / G_R3RD */
enum { T_PACKER, T_SPRING, T_SBUMP, T_FBUMP, T_SREB, T_FREB };
enum { W_CAMBER, W_PRESS, W_RIDE, W_PACKER, W_SPRING, W_RUBBER, W_SBUMP, W_FBUMP, W_SREB, W_FREB, W_DISC, W_PAD };

typedef struct GenDef {
    const char *sec;   /* section in the HDV and the .svm */
    const char *name;  /* key without Range / Setting */
    const char *gizmo; /* suffix after APP_SPINBOX_GARAGE_ */
} GenDef;

static const GenDef k_gen[GEN_N] = {
    {"GENERAL", "Fuel", "FUELLEVEL"},
    {"GENERAL", "FrontTireCompound", "FRONTTIRECOMPOUND"},
    {"GENERAL", "RearTireCompound", "REARTIRECOMPOUND"},
    {"GENERAL", "CGRight", "WEIGHTLATERAL"},
    {"GENERAL", "CGRear", "WEIGHTDISTRIB"},
    {"GENERAL", "Wedge", "WEIGHTWEDGE"},
    {"SUSPENSION", "FrontAntiSway", "FRONTANTISWAY"},
    {"SUSPENSION", "RearAntiSway", "REARANTISWAY"},
    {"SUSPENSION", "FrontToeIn", "FRONTTOEIN"},
    {"SUSPENSION", "RearToeIn", "REARTOEIN"},
    {"LEFTFENDER", "FenderFlare", "LEFTFENDERFLARE"},
    {"RIGHTFENDER", "FenderFlare", "RIGHTFENDERFLARE"},
    {"SUSPENSION", "LeftCaster", "LEFTCASTER"},
    {"SUSPENSION", "RightCaster", "RIGHTCASTER"},
    {"SUSPENSION", "LeftTrackBar", "LEFTTRACKBAR"},
    {"SUSPENSION", "RightTrackBar", "RIGHTTRACKBAR"},
    {"SUSPENSION", "Front3rdPacker", "FRONT3RDPACKERS"},
    {"SUSPENSION", "Front3rdSpring", "FRONT3RDSPRING"},
    {"SUSPENSION", "Front3rdSlowBump", "FRONT3RDSLOWBUMP"},
    {"SUSPENSION", "Front3rdFastBump", "FRONT3RDFASTBUMP"},
    {"SUSPENSION", "Front3rdSlowRebound", "FRONT3RDSLOWREBOUND"},
    {"SUSPENSION", "Front3rdFastRebound", "FRONT3RDFASTREBOUND"},
    {"SUSPENSION", "Rear3rdPacker", "REAR3RDPACKERS"},
    {"SUSPENSION", "Rear3rdSpring", "REAR3RDSPRING"},
    {"SUSPENSION", "Rear3rdSlowBump", "REAR3RDSLOWBUMP"},
    {"SUSPENSION", "Rear3rdFastBump", "REAR3RDFASTBUMP"},
    {"SUSPENSION", "Rear3rdSlowRebound", "REAR3RDSLOWREBOUND"},
    {"SUSPENSION", "Rear3rdFastRebound", "REAR3RDFASTREBOUND"},
    {"FRONTWING", "FW", "FRONTWING"},
    {"REARWING", "RW", "REARWING"},
    {"BODYAERO", "Radiator", "RADIATOR"},
    {"BODYAERO", "BrakeDuct", "BRAKEDUCTS"},
    {"CONTROLS", "RearBrake", "BRAKEBALANCE"},
    {"CONTROLS", "BrakePressure", "BRAKEPRESSURE"},
    {"CONTROLS", "HandbrakePress", "HANDBRAKEPRESSURE"},
    {"CONTROLS", "SteerLock", "STEERLOCK"},
    {"DRIVELINE", "DiffPump", "DIFFPUMP"},
    {"DRIVELINE", "DiffPower", "DIFFPOWER"},
    {"DRIVELINE", "DiffCoast", "DIFFCOAST"},
    {"DRIVELINE", "DiffPreload", "DIFFPRELOAD"},
    {"DRIVELINE", "RearSplit", "TORQUESPLIT"},
    {"ENGINE", "RevLimit", "REVLIMITER"},
    {"ENGINE", "EngineBoost", "ENGINEMAP"},
    {"ENGINE", "EngineBrakingMap", "ENGINEBRAKEMAP"},
    {"DRIVELINE", "FinalDrive", "GEARFINAL"},
    {"DRIVELINE", "Reverse", "GEARREVERSE"},
    {"DRIVELINE", "Gear1", "GEARONE"},
    {"DRIVELINE", "Gear2", "GEARTWO"},
    {"DRIVELINE", "Gear3", "GEARTHREE"},
    {"DRIVELINE", "Gear4", "GEARFOUR"},
    {"DRIVELINE", "Gear5", "GEARFIVE"},
    {"DRIVELINE", "Gear6", "GEARSIX"},
    {"DRIVELINE", "Gear7", "GEARSEVEN"},
    {"GENERAL", "NumPitstops", "NUMPITSTOPS"},
    {"GENERAL", "Pitstop1", "PITSTOPONE"},
    {"GENERAL", "Pitstop2", "PITSTOPTWO"},
    {"GENERAL", "Pitstop3", "PITSTOPTHREE"},
};

/* Line labels of the monitor pages (UI.OSC), for the harness's page listing. */
static const char *const k_gen_label[GEN_N] = {
    "STARTING FUEL", "TIRE COMPOUND", "REAR TIRE COMPOUND", "LATERAL (L:R)", "DISTRIBUTION (F:R)", "WEDGE",
    "FRONT ANTI-ROLL BAR", "REAR ANTI-ROLL BAR", "FRONT TOE IN", "REAR TOE IN", "FENDER FLARE (L)", "FENDER FLARE (R)",
    "CASTER (L)", "CASTER (R)", "TRACK BAR (L)", "TRACK BAR (R)", "FRONT 3RD PACKERS", "FRONT 3RD SPRING",
    "FRONT 3RD SLOW BUMP", "FRONT 3RD FAST BUMP", "FRONT 3RD SLOW REBOUND", "FRONT 3RD FAST REBOUND", "REAR 3RD PACKERS",
    "REAR 3RD SPRING", "REAR 3RD SLOW BUMP", "REAR 3RD FAST BUMP", "REAR 3RD SLOW REBOUND", "REAR 3RD FAST REBOUND",
    "FRONT DOWNFORCE", "REAR DOWNFORCE", "GRILLE TAPE", "BRAKE DUCT SIZE", "BRAKE BIAS (F:R)", "BRAKE PRESSURE",
    "HANDBRAKE PRESSURE", "STEERING LOCK", "PUMP", "POWER", "COAST", "PRELOAD", "TORQUE SPLIT (F:R)", "REV LIMIT",
    "BOOST MAPPING", "ENGINE BRAKE MAP", "FINAL", "REVERSE", "1st GEAR", "2nd GEAR", "3rd GEAR", "4th GEAR",
    "5th GEAR", "6th GEAR", "7th GEAR", "NUMBER OF STOPS", "STOP 1", "STOP 2", "STOP 3",
};

static const char *const k_wheel_name[WHEEL_K] = {"Camber", "Pressure", "RideHeight", "Packer", "Spring", "SpringRubber",
                                                  "SlowBump", "FastBump", "SlowRebound", "FastRebound", "BrakeDisc", "BrakePad"};
static const char *const k_wheel_gizmo[WHEEL_K] = {"CAMBER", "PRESSURE", "RIDEHEIGHT", "PACKERS", "SPRING", 0,
                                                   "SLOWBUMP", "FASTBUMP", "SLOWREBOUND", "FASTREBOUND", "BRAKEDISC", 0};
static const char *const k_wheel_label[WHEEL_K] = {"CAMBER", "TIRE PRESSURE", "RIDE HEIGHT", "PACKERS", "SPRING RATE", "SPRING RUBBER",
                                                   "SLOW BUMP", "FAST BUMP", "SLOW REBOUND", "FAST REBOUND", "BRAKE DISC", "BRAKE PAD"};
static const char *const k_corner_sec[4] = {"FRONTLEFT", "FRONTRIGHT", "REARLEFT", "REARRIGHT"};
static const char *const k_corner_gizmo[4] = {"FL", "FR", "RL", "RR"};

typedef struct GSet {
    double min, step; /* value = min + step x step index; angles in radians, the rev limit in rad/s (spec 1.1) */
    int count, cur, factory;
    unsigned char present, locked;
} GSet;

typedef struct Garage {
    GSet s[SET_ALL];
    int symmetric, custom, modified;
    double basic[4]; /* Downforce, Balance, Ride, Gearing (spec 4) */
    char notes[256];
} Garage;

/* The vehicle's garage keys (spec 1.2), read from the merged HDV and the engine of the vehicle being read. */
typedef struct Veh {
    int rev_ok, slow_fast, limit_fast, spring_arb, no_arb, flags, rules, sym, forward;
    int allow_gears, allow_final, compound_restr;
    double wedge_pushrod;
} Veh;

static void veh_read(Veh *v) {
    v->rules = (int)phys_hdv("GENERAL", "Rules", 0, 0);
    v->flags = (int)phys_hdv("GENERAL", "GarageDisplayFlags", 0, 0);
    v->sym = phys_hdv("GENERAL", "Symmetric", 0, 1.0f) != 0.0f;
    v->wedge_pushrod = phys_hdv("GENERAL", "WedgePushrod", 0, 0);
    v->slow_fast = phys_hdv("SUSPENSION", "ApplySlowToFastDampers", 0, 0) != 0.0f;
    v->limit_fast = phys_hdv("SUSPENSION", "LimitFastDampers", 0, 1.0f) != 0.0f;
    v->spring_arb = phys_hdv("SUSPENSION", "SpringBasedAntiSway", 0, 0) != 0.0f;
    v->no_arb = phys_hdv("SUSPENSION", "AllowNoAntiSway", 0, 0) != 0.0f;
    v->allow_gears = phys_hdv("DRIVELINE", "AllowGearingChanges", 0, 1.0f) != 0.0f;
    v->allow_final = phys_hdv("DRIVELINE", "AllowFinalDriveChanges", 0, 1.0f) != 0.0f;
    v->forward = (int)phys_hdv("DRIVELINE", "ForwardGears", 0, 5);
    if (v->forward > PHYS_GEARS_MAX) v->forward = PHYS_GEARS_MAX;
    v->compound_restr = (int)phys_hdv("PITMENU", "CompoundRestrictions", 0, 0);
    v->rev_ok = phys_engine("RevLimitAvailable", 0, 1.0f) != 0.0f;
}

/* ---------- the track: GDB limits of the stock car rules, settings folder, fuel per lap ---------- */

enum { L_MINRW, L_MAXRW, L_MINRSPRING, L_MAXRWEIGHT, L_MAXFUEL, L_FINAL, L_DAMP, L_COUNT = L_DAMP + 16 };
static const char *const k_limit_keys[L_DAMP] = {"MinRearSpoilerAngle", "MaxRearSpoilerAngle", "MinRearSpring", "MaxRearWeight",
                                                  "MaxFuelCapacity", "FinalDriveRatio"};
static const char *const k_damp_keys[4] = {"SlowBump", "FastBump", "SlowRebound", "FastRebound"};

typedef struct Trk {
    char gdb[320];
    int read;
    char folder[96]; /* the Settings folder's name: SettingsFolder in title case, through the dictionary */
    char key[96];    /* the track's key of the .gal: SettingsFolder as written (sub_5B8C90) */
    char copy[8][96];
    int copies;
    int road; /* the track flag of the stock car rules: 0 on the oval TrackTypes (spec_transmission_joueur 2.3) */
    int has[L_COUNT];
    double lim[L_COUNT];
    double fuel_use, fuel_mult, free_settings, parc_ferme;
    int have_free, have_parc;
} Trk;

static Trk g_trk;

static char *trim(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    if (*s == '"') {
        s++;
        e = strchr(s, '"');
        if (e) *e = 0;
    }
    return s;
}

static const char *next_text_line(const char *p, char *out, size_t cap) {
    size_t n = 0;
    while (*p && *p != '\n' && *p != '\r') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    if (*p == '\r') p++;
    if (*p == '\n') p++;
    out[n] = 0;
    return p;
}

/* A comment starts at // outside quotes. */
static void cut_comment(char *line) {
    int quoted = 0;
    char *p;
    for (p = line; *p; p++) {
        if (*p == '"') quoted = !quoted;
        if (!quoted && p[0] == '/' && p[1] == '/') {
            *p = 0;
            return;
        }
    }
}

/* The file named like base with another extension, in base's folder, without the case. */
static int sibling_file(const char *base, const char *ext, char *out, size_t cap) {
    char dir[PATH_CAP], stem[128], want[160], *names = 0;
    const char *slash = strrchr(base, '/'), *dot;
    int n, i, found = 0;
    const char *p;
    if (!slash) slash = strrchr(base, '\\');
    str_copy(stem, sizeof(stem), slash ? slash + 1 : base);
    dot = strrchr(stem, '.');
    if (dot) stem[dot - stem] = 0;
    snprintf(want, sizeof(want), "%s%s", stem, ext);
    parent_of(base, dir, sizeof(dir));
    n = dir_list(dir, &names);
    for (i = 0, p = names; i < n && p; i++, p += strlen(p) + 1) {
        if (strcasecmp(p, want) == 0) {
            snprintf(out, cap, "%s/%s", dir, p);
            found = 1;
            break;
        }
    }
    free(names);
    return found;
}

static void title_case(char *t);

/* A track's name in the game's list when its GDB has no SettingsFolder: the GDB's file name in capitals. */
static void track_name(const char *gdb, char *out, size_t cap) {
    const char *s = strrchr(gdb, '/'), *b = strrchr(gdb, '\\');
    char *p;
    if (b > s) s = b;
    str_copy(out, cap, s ? s + 1 : gdb);
    p = strrchr(out, '.');
    if (p) *p = 0;
    for (p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

/* A Settings folder's name as the game makes it from the track's key (sub_5BBFF0): in title case, then through the
   dictionary (the real game's folders: "Brianza_Jr" for Brianza_JR). */
static void folder_name(const char *key, char *out, size_t cap) {
    char t[96];
    str_copy(t, sizeof(t), key);
    title_case(t);
    str_copy(out, cap, lang_tr(t));
}

static void trk_sync(void) {
    const char *gdb = phys_track_gdb();
    uint8_t *data = 0;
    size_t size = 0;
    if (g_trk.read && strcmp(gdb, g_trk.gdb) == 0) return;
    memset(&g_trk, 0, sizeof(g_trk));
    str_copy(g_trk.gdb, sizeof(g_trk.gdb), gdb);
    g_trk.read = 1;
    g_trk.road = 1;
    g_trk.fuel_mult = 1.0;
    if (!gdb[0] || !read_file(gdb, &data, &size)) return;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    {
        const char *p = (const char *)data;
        char line[320];
        while (*p) {
            char *eq, *key, *val;
            int k;
            p = next_text_line(p, line, sizeof(line));
            cut_comment(line);
            eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            key = trim(line);
            val = trim(eq + 1);
            if (strcasecmp(key, "SettingsFolder") == 0 && !g_trk.key[0]) {
                str_copy(g_trk.key, sizeof(g_trk.key), val);
            } else if (strcasecmp(key, "SettingsCopy") == 0 && g_trk.copies < 8) {
                str_copy(g_trk.copy[g_trk.copies++], sizeof(g_trk.copy[0]), val);
            } else if (strcasecmp(key, "TrackType") == 0) {
                static const char *const ovals[5] = {"superspeedway oval", "speedway", "speedway oval", "short track", "short track oval"};
                g_trk.road = 1;
                for (k = 0; k < 5; k++) {
                    if (strcasecmp(val, ovals[k]) == 0) g_trk.road = 0;
                }
            } else if (strcasecmp(key, "PlayerFuelMult") == 0) {
                g_trk.fuel_mult = atof(val);
            } else if (strcasecmp(key, "FreeSettings") == 0) {
                g_trk.free_settings = atof(val);
                g_trk.have_free = 1;
            } else if (strcasecmp(key, "ParcFerme") == 0) {
                g_trk.parc_ferme = atof(val);
                g_trk.have_parc = 1;
            } else {
                for (k = 0; k < L_DAMP; k++) {
                    if (strcasecmp(key, k_limit_keys[k]) == 0 && !g_trk.has[k]) {
                        g_trk.has[k] = 1;
                        g_trk.lim[k] = atof(val);
                    }
                }
                for (k = 0; k < 16; k++) {
                    char name[48];
                    snprintf(name, sizeof(name), "%s%s%s", (k & 1) ? "Max" : "Min", (k & 8) ? "Rear" : "Front", k_damp_keys[(k >> 1) & 3]);
                    if (strcasecmp(key, name) == 0 && !g_trk.has[L_DAMP + k]) {
                        g_trk.has[L_DAMP + k] = 1;
                        g_trk.lim[L_DAMP + k] = atof(val);
                    }
                }
            }
        }
    }
    free(data);
    if (!g_trk.key[0]) track_name(gdb, g_trk.key, sizeof(g_trk.key));
    folder_name(g_trk.key, g_trk.folder, sizeof(g_trk.folder));
    {
        /* FuelUse of the track's AIW, the "lap length" of the fuel estimate (spec_stands 3.1). */
        char aiw[320];
        if (sibling_file(gdb, ".aiw", aiw, sizeof(aiw)) && read_file(aiw, &data, &size)) {
            const char *p;
            char line[256];
            size_t k;
            data = xrealloc(data, size + 1);
            /* NUL bytes in the header comment (twelve installed AIW) read as blanks, as track.c reads them. */
            for (k = 0; k < size; k++) {
                if (!data[k]) data[k] = ' ';
            }
            data[size] = 0;
            for (p = (const char *)data; *p;) {
                char *s;
                p = next_text_line(p, line, sizeof(line));
                s = trim(line);
                if (strncasecmp(s, "FuelUse=", 8) == 0) {
                    g_trk.fuel_use = atof(s + 8);
                    break;
                }
            }
            free(data);
        }
    }
}

/* ---------- number texts as the game prints them (spec 2.2) ---------- */

/* "%d" of a double: the x87 conversion to the nearest, ties to even. */
static int dint(double v) {
    return (int)rint(v);
}

/* "%<width>.<dec>f" as the game's CRT prints it: a value exactly halfway rounds away from zero (5.125 -> 5.13).
   newlib rounds those ties to even, so the digits come from a longer expansion and are rounded here. */
static void ffix(char *out, size_t cap, double v, int dec, int width) {
    char buf[160], digits[160], res[160];
    const char *dot;
    int neg = signbit(v) != 0, ip, len = 0, r = 0, k;
    if (!isfinite(v)) {
        snprintf(out, cap, "%*.*f", width, dec, v);
        return;
    }
    snprintf(buf, sizeof(buf), "%.*f", dec + 24, fabs(v));
    dot = strchr(buf, '.');
    if (!dot) {
        snprintf(out, cap, "%*.*f", width, dec, v);
        return;
    }
    ip = (int)(dot - buf);
    for (k = 0; k < ip; k++) digits[len++] = buf[k];
    for (k = 0; k < dec; k++) digits[len++] = dot[1 + k];
    if (dot[1 + dec] >= '5') {
        for (k = len - 1; k >= 0; k--) {
            if (digits[k] == '9') {
                digits[k] = '0';
            } else {
                digits[k]++;
                break;
            }
        }
        if (k < 0) {
            memmove(digits + 1, digits, (size_t)len);
            digits[0] = '1';
            len++;
            ip++;
        }
    }
    if (neg) res[r++] = '-';
    for (k = 0; k < ip; k++) res[r++] = digits[k];
    if (dec > 0) {
        res[r++] = '.';
        for (k = 0; k < dec; k++) res[r++] = digits[ip + k];
    }
    res[r] = 0;
    snprintf(out, cap, "%*s", width, res);
}

/* Appends a fixed-point number then a suffix. */
static void ffix_cat(char *out, size_t cap, double v, int dec, int width, const char *suffix) {
    char num[64];
    ffix(num, sizeof(num), v, dec, width);
    snprintf(out, cap, "%s%s", num, suffix);
}

/* The game's title case of a settings folder (sub_5B8C40): the first character in capitals, then each character after
   an ASCII letter in small letters and each one after anything else in capitals (ASCII letters only). */
static void title_case(char *t) {
    unsigned char *p = (unsigned char *)t;
    if (!p || !*p) return;
    if (*p >= 'a' && *p <= 'z') *p = (unsigned char)(*p - 32);
    for (p++; *p; p++) {
        int prev_letter = (p[-1] >= 'a' && p[-1] <= 'z') || (p[-1] >= 'A' && p[-1] <= 'Z');
        if (prev_letter && *p >= 'A' && *p <= 'Z') *p = (unsigned char)(*p + 32);
        else if (!prev_letter && *p >= 'a' && *p <= 'z') *p = (unsigned char)(*p - 32);
    }
}

/* The number, a space and the unit through the dictionary (the garage's units, sub_5B3960; spec_langue 2.6). */
static void ffix_unit(char *out, size_t cap, double v, int dec, int width, const char *unit) {
    char num[64];
    ffix(num, sizeof(num), v, dec, width);
    snprintf(out, cap, "%s %s", num, lang_tr(unit));
}

static void thousands(char *out, size_t cap, int v) {
    char d[24], res[40];
    int n, k, r = 0;
    snprintf(d, sizeof(d), "%d", v < 0 ? -v : v);
    n = (int)strlen(d);
    if (v < 0) res[r++] = '-';
    for (k = 0; k < n; k++) {
        if (k && (n - k) % 3 == 0) res[r++] = ',';
        res[r++] = d[k];
    }
    res[r] = 0;
    str_copy(out, cap, res);
}

/* ---------- building the object from the vehicle, and giving it back to the physics ---------- */

/* The object's index of forward gear n (1..PHYS_GEARS_MAX), and the gear of an index (0: not a forward gear). */
static int gear_idx(int n) {
    return n <= 7 ? G_GEAR1 + n - 1 : G_GEAR8 + n - 8;
}

static int gear_no(int idx) {
    if (idx >= G_GEAR1 && idx < G_GEAR1 + 7) return idx - G_GEAR1 + 1;
    if (idx >= G_GEAR8 && idx < SET_ALL) return idx - G_GEAR8 + 8;
    return 0;
}

static void key_of(int idx, int alt, char *key, size_t cap) {
    if (idx >= G_GEAR8) {
        snprintf(key, cap, "DRIVELINE.Gear%d", gear_no(idx));
    } else if (idx < GEN_N) {
        if (alt) snprintf(key, cap, "SUSPENSION.%sFenderFlare", idx == G_LFLARE ? "Left" : "Right");
        else snprintf(key, cap, "%s.%s", k_gen[idx].sec, k_gen[idx].name);
    } else {
        int w = (idx - GEN_N) / WHEEL_K, k = (idx - GEN_N) % WHEEL_K;
        snprintf(key, cap, "%s.%s", k_corner_sec[w], k_wheel_name[k]);
    }
}

/* The physics' setting of an index: factory (as read) or current. The two fender lines ([LEFTFENDER] FenderFlare and
   [SUSPENSION] LeftFenderFlare) write the same setting, the one read last wins (spec 1.3). */
static const PhysSetting *phys_get(int idx, int factory) {
    char key[64];
    const PhysSetting *a, *b;
    key_of(idx, 0, key, sizeof(key));
    a = factory ? phys_setting_factory(key) : phys_setting_find(key);
    if (idx == G_LFLARE || idx == G_RFLARE) {
        key_of(idx, 1, key, sizeof(key));
        b = factory ? phys_setting_factory(key) : phys_setting_find(key);
        if (b && (!a || b > a)) return b;
    }
    return a;
}

/* Angles are read in radians, the rev limit in rad/s (spec 1.1); the texts convert back. */
static double unit_factor(int idx) {
    if (idx == G_FTOE || idx == G_RTOE || idx == G_LCASTER || idx == G_RCASTER || idx == G_STEER) return GAR_PI / 180.0;
    if (idx >= GEN_N && idx < SET_N && (idx - GEN_N) % WHEEL_K == W_CAMBER) return GAR_PI / 180.0;
    if (idx == G_REV) return GAR_PI / 30.0;
    return 1.0;
}

static int is_gear(int idx) {
    return gear_no(idx) > 0;
}

/* Every one of the 105 settings exists: a range missing from the files is one step of value 0, present (spec 1.1);
   the torque split without its range is 0.5. Gears past ForwardGears are absent (the engine's gears 8 and up too);
   AllowGearingChanges and AllowFinalDriveChanges lock the gears and the final drive. */
static void gar_from_phys(Garage *g, const Veh *v, int factory) {
    const PhysSetting *rev = phys_get(G_REVERSE, factory);
    int i;
    memset(g, 0, sizeof(*g));
    for (i = 0; i < SET_ALL; i++) {
        GSet *s = &g->s[i];
        const PhysSetting *p = phys_get(i, factory);
        double f = unit_factor(i);
        s->present = 1;
        s->count = 1;
        if (p) {
            s->min = p->dbase * f;
            s->step = p->dstep * f;
            s->count = p->count < 1 ? 1 : p->count;
            s->cur = p->setting < 0 ? 0 : p->setting >= s->count ? s->count - 1 : p->setting;
        } else if (i == G_SPLIT) {
            s->min = 0.5;
        }
        if (is_gear(i)) {
            s->present = gear_no(i) <= v->forward;
            s->locked = !v->allow_gears;
            if (!p && rev) s->count = rev->count < 1 ? 1 : rev->count;
        } else if (i == G_REVERSE) {
            s->locked = !v->allow_gears;
        } else if (i == G_FINAL) {
            s->locked = !v->allow_final;
        }
        s->factory = s->cur;
    }
    g->symmetric = v->sym;
    g->custom = 1;
    for (i = 0; i < 4; i++) g->basic[i] = 0.5;
}

/* The physics takes the steps of the object through the phys_setting_* API. */
static void push_phys(const Garage *g) {
    int i, alt;
    for (i = 0; i < SET_ALL; i++) {
        for (alt = 0; alt < ((i == G_LFLARE || i == G_RFLARE) ? 2 : 1); alt++) {
            char key[64];
            PhysSetting *p;
            key_of(i, alt, key, sizeof(key));
            p = phys_setting_find(key);
            if (!p) continue;
            p->setting = g->s[i].cur < 0 ? 0 : g->s[i].cur >= p->count ? p->count - 1 : g->s[i].cur;
        }
    }
}

/* ---------- rules (spec 3) ---------- */

static double gval(const GSet *s) {
    return s->min + s->step * (double)s->cur;
}

static double gval_at(const GSet *s, int c) {
    return s->min + s->step * (double)c;
}

static int clampc(const GSet *s, int c) {
    return c < 0 ? 0 : c >= s->count ? s->count - 1 : c;
}

/* Gear n (1..7, the engine's up to PHYS_GEARS_MAX) strictly between its neighbours (spec 3.3). */
static void gear_order(Garage *g, int n) {
    GSet *s = &g->s[gear_idx(n)];
    int k;
    if (!s->present) return;
    for (k = n + 1; k <= PHYS_GEARS_MAX; k++) {
        const GSet *nx = &g->s[gear_idx(k)];
        if (!nx->present) continue;
        if (s->cur >= nx->cur) s->cur = nx->cur - 1 < 0 ? 0 : nx->cur - 1;
        break;
    }
    if (n > 1) {
        const GSet *pv = &g->s[gear_idx(n - 1)];
        if (s->cur <= pv->cur) s->cur = pv->cur + 1 > s->count - 1 ? s->count - 1 : pv->cur + 1;
    }
}

/* Slow and fast dampers (spec 3.4): pairs of each wheel and of the third springs. */
static void damper_rules(Garage *g, const Veh *v, int changed) {
    int u, pr;
    for (u = 0; u < 6; u++) {
        for (pr = 0; pr < 2; pr++) {
            int si, fi, fixed = 0;
            GSet *slow, *fast;
            if (u < 4) {
                si = WIDX(u, pr ? W_SREB : W_SBUMP);
                fi = WIDX(u, pr ? W_FREB : W_FBUMP);
            } else {
                int base = u == 4 ? G_F3RD : G_R3RD;
                si = base + (pr ? T_SREB : T_SBUMP);
                fi = base + (pr ? T_FREB : T_FBUMP);
            }
            slow = &g->s[si];
            fast = &g->s[fi];
            if (v->slow_fast) {
                if (slow->count == fast->count) fast->cur = slow->cur;
                continue;
            }
            if (!v->limit_fast) continue;
            while (gval(fast) > 1.0001 * gval(slow)) {
                if (changed == si) {
                    if (fast->cur <= 0) break;
                    fast->cur--;
                } else {
                    if (slow->cur >= slow->count - 1) break;
                    slow->cur++;
                }
                fixed = 1;
            }
            if (fixed && u < 4 && g->symmetric) {
                GSet *os = &g->s[si + ((u ^ 1) - u) * WHEEL_K], *of = &g->s[fi + ((u ^ 1) - u) * WHEEL_K];
                if (os->count == slow->count) os->cur = slow->cur;
                if (of->count == fast->count) of->cur = fast->cur;
            }
        }
    }
}

/* Final drive ratio of a step, bevel included (0 without teeth). */
static double final_ratio(int c) {
    int a = 0, b = 0, bi = 0, bo = 0;
    phys_final_teeth(c, &a, &b);
    phys_bevel_teeth(&bi, &bo);
    return a > 0 && bi > 0 ? ((double)b * (double)bo) / ((double)a * (double)bi) : 0;
}

/* Overall ratio of a gear step with a final drive step (spec 2.3, rapports). */
static double overall_ratio(int gear, int fin) {
    int a = 0, b = 0, fa = 0, fb = 0, bi = 0, bo = 0;
    double den;
    phys_gear_teeth(gear, &a, &b);
    phys_final_teeth(fin, &fa, &fb);
    phys_bevel_teeth(&bi, &bo);
    den = (double)bi * (double)fa * (double)a;
    return den != 0 ? ((double)bo * (double)b * (double)fb) / den : 0;
}

#define SIX_INCHES 0.1523746

/* Stock car rules (spec 3.6), Rules=1. */
static void stock_car(Garage *g, const Veh *v, int changed) {
    GSet *fl = &g->s[WIDX(0, W_RIDE)], *fr = &g->s[WIDX(1, W_RIDE)], *rl = &g->s[WIDX(2, W_RIDE)], *rr = &g->s[WIDX(3, W_RIDE)];
    int c, w, k;
    if (v->rules != 1) return;
    if (g_trk.has[L_MINRW]) {
        GSet *s = &g->s[G_RW];
        while (gval(s) <= g_trk.lim[L_MINRW] && s->cur < s->count - 1) s->cur++;
    }
    if (g_trk.has[L_MAXRW]) {
        GSet *s = &g->s[G_RW];
        while (gval(s) >= g_trk.lim[L_MAXRW] && s->cur > 0) s->cur--;
    }
    if (g_trk.has[L_MINRSPRING]) {
        for (w = 2; w < 4; w++) {
            GSet *s = &g->s[WIDX(w, W_SPRING)];
            while (gval(s) <= g_trk.lim[L_MINRSPRING] && s->cur < s->count - 1) s->cur++;
        }
    }
    for (k = 0; k < 16; k++) {
        if (!g_trk.has[L_DAMP + k]) continue;
        for (w = (k & 8) ? 2 : 0; w < ((k & 8) ? 4 : 2); w++) {
            GSet *s = &g->s[WIDX(w, W_SBUMP + ((k >> 1) & 3))];
            if (k & 1) {
                while (gval(s) >= g_trk.lim[L_DAMP + k] && s->cur > 0) s->cur--;
            } else {
                while (gval(s) <= g_trk.lim[L_DAMP + k] && s->cur < s->count - 1) s->cur++;
            }
        }
    }
    if (g_trk.has[L_MAXRWEIGHT]) {
        GSet *s = &g->s[G_CGREAR];
        while (gval(s) >= g_trk.lim[L_MAXRWEIGHT] && s->cur > 0) s->cur--;
    }
    if (g_trk.has[L_MAXFUEL]) {
        GSet *s = &g->s[G_FUEL];
        while (s->count > 1 && gval_at(s, s->count - 1) >= g_trk.lim[L_MAXFUEL]) s->count--;
        s->cur = clampc(s, s->cur);
        s->factory = clampc(s, s->factory);
    }
    if (g_trk.has[L_FINAL]) {
        GSet *s = &g->s[G_FINAL];
        double best = 1e300;
        int pick = s->cur;
        for (c = 0; c < s->count; c++) {
            double d = fabs(final_ratio(c) - g_trk.lim[L_FINAL]);
            if (d < best) {
                best = d;
                pick = c;
            }
        }
        s->cur = pick;
    }
    {
        /* The front right ride height follows the three others: FL - RL + RR, the nearest step. */
        double target = gval(fl) - gval(rl) + gval(rr), best = 1e300;
        int pick = fr->cur;
        for (c = 0; c < fr->count; c++) {
            double d = fabs(gval_at(fr, c) - target);
            if (d < best) {
                best = d;
                pick = c;
            }
        }
        fr->cur = pick;
    }
    if (!g_trk.road) {
        while (gval(rr) < SIX_INCHES && rr->cur < rr->count - 1) rr->cur++;
        g->s[G_FCOMP].cur = 0;
        g->s[G_RCOMP].cur = 0;
    } else if (gval(rl) < SIX_INCHES && gval(rr) < SIX_INCHES) {
        GSet *t = changed == WIDX(2, W_RIDE) ? rl : changed == WIDX(3, W_RIDE) ? rr : (gval(rl) > gval(rr) ? rl : rr);
        while (gval(t) < SIX_INCHES && t->cur < t->count - 1) t->cur++;
    }
}

/* The rules after a change of `changed`, or all of them at a reading (changed < 0): gear order, dampers, compounds,
   stock car, then a locked or absent setting back to its factory step (spec 3.3 to 3.7). */
static void rules(Garage *g, const Veh *v, int changed) {
    int i;
    if (changed < 0) {
        for (i = 1; i <= PHYS_GEARS_MAX; i++) gear_order(g, i);
    } else if (is_gear(changed)) {
        gear_order(g, gear_no(changed));
    }
    damper_rules(g, v, changed);
    if (v->compound_restr & 2) {
        if (changed == G_RCOMP) g->s[G_FCOMP].cur = clampc(&g->s[G_FCOMP], g->s[G_RCOMP].cur);
        else if (changed == G_FCOMP || changed < 0) g->s[G_RCOMP].cur = clampc(&g->s[G_RCOMP], g->s[G_FCOMP].cur);
    }
    stock_car(g, v, changed);
    for (i = 0; i < SET_ALL; i++) {
        GSet *s = &g->s[i];
        if ((changed < 0 || i == changed) && (s->locked || !s->present)) s->cur = s->factory;
    }
}

static int custom_exempt(int idx) {
    return idx == G_FUEL || idx == G_FCOMP || idx == G_RCOMP || (idx >= G_STOPS && idx <= G_STOP1 + 2);
}

/* One change of a setting (spec 3.1): bounded, rules, the symmetric copies, rules again. */
static void change(Garage *g, const Veh *v, int idx, int step) {
    static int before[SET_ALL];
    GSet *s = &g->s[idx];
    int old = s->cur, i, others = 0;
    for (i = 0; i < SET_ALL; i++) before[i] = g->s[i].cur;
    s->cur = clampc(s, step);
    if (g->symmetric) {
        rules(g, v, idx);
        if (idx >= GEN_N && idx < SET_N) {
            int w = (idx - GEN_N) / WHEEL_K, k = (idx - GEN_N) % WHEEL_K;
            GSet *o = &g->s[WIDX(w ^ 1, k)];
            if (o->count == s->count) o->cur = s->cur;
        } else {
            static const int left[3] = {G_LFLARE, G_LCASTER, G_LTRACK};
            for (i = 0; i < 3; i++) {
                GSet *l = &g->s[left[i]], *r = &g->s[left[i] + 1];
                if (l->count != r->count) continue;
                if (idx == left[i]) r->cur = l->cur;
                else l->cur = r->cur;
            }
        }
    }
    rules(g, v, idx);
    if (s->cur != old) {
        g->modified = 1;
        if (!custom_exempt(idx)) g->custom = 1;
    }
    for (i = 0; i < SET_ALL; i++) {
        if (i != idx && g->s[i].cur != before[i]) others = 1;
    }
    if (others) g->modified = g->custom = 1;
}

/* ---------- the monitor's garage object and its state ---------- */

static Garage g_gar;
static Veh g_veh;
static int g_ready;
static int g_gear_top; /* the first gear the page's gear spinners show, less one (gear_top) */
static int g_dirty = 1;
static unsigned char g_live[SET_ALL];
static char g_txt[SET_ALL][40];
static int g_units, g_damper, g_speed, g_rel, g_horiz;
static int g_drive; /* 0 rear, 1 four, 2 front wheel drive */
static double g_lpl; /* laps per litre (spec 2.3) */
static int g_fixed, g_parc, g_free_mask;
/* The game's garage lock (dword_B237B8, set by sub_5BC880): a server with Fixed Setups, a client holding the server's fixed
   setup (its text, the received message's in the game: NetComm+0x7E44). */
static int g_net_fixed_rule;
static char *g_fixed_text;
static int g_driving; /* the player's car is out of the garage (garage_frame): a setup given now waits for its next preparation */
static char g_cur_name[128]; /* "" for <Factory Defaults> */
static char g_root[PATH_CAP], g_userdir[PATH_CAP];
static char g_veh_path[PATH_CAP], g_veh_class[96];
static char g_up_type[32][48];
static int g_up_levels[32], g_up_n;
static double g_tyre_t[4][3], g_tyre_p[4];
static char g_message[64];

static int restricted(void) {
    return g_fixed || g_parc;
}

/* Fixed setup or parc ferme: only the FreeSettings (spec 3.8). */
static int context_allows(int idx) {
    int m = g_free_mask;
    if (!restricted()) return 1;
    if (idx >= GEN_N) return 0;
    switch (idx) {
    case G_STEER: return (m & 1) != 0;
    case G_BPRESS:
    case G_HBPRESS: return (m & 2) != 0;
    case G_FUEL: return (m & 4) != 0;
    case G_STOPS:
    case G_STOP1:
    case G_STOP1 + 1:
    case G_STOP1 + 2: return (m & 8) != 0;
    case G_FCOMP:
    case G_RCOMP: return (m & 16) != 0;
    case G_BIAS: return (m & 32) != 0;
    case G_FW: return (m & 64) != 0;
    case G_REV:
    case G_BOOST:
    case G_EBMAP: return (m & 128) != 0;
    default: return 0;
    }
}

/* A neighbour step survives the rules (spec 3.9): cran - 1 and cran + 1, every step for the compounds. */
static int survives(const Garage *g, const Veh *v, int idx) {
    static Garage t;
    const GSet *s = &g->s[idx];
    int c, lo = s->cur - 1, hi = s->cur + 1;
    if (idx == G_FCOMP || idx == G_RCOMP) {
        lo = 0;
        hi = s->count - 1;
    }
    for (c = lo; c <= hi; c++) {
        if (c == s->cur || c < 0 || c >= s->count) continue;
        t = *g;
        change(&t, v, idx, c);
        if (t.s[idx].cur != s->cur) return 1;
    }
    return 0;
}

/* ---------- texts (spec 2) ---------- */

static void length_text(char *out, size_t cap, double m, int dec_metric, int dec_imp) {
    if (g_units) ffix_unit(out, cap, m * 100.0 * 0.3937007874, dec_imp, 0, "in");
    else ffix_unit(out, cap, m * 100.0, dec_metric, 0, "cm");
}

/* Composed units: each part through the dictionary ("lbs" "/" "in", "N" "/" "mm"...). */
static void rate_text(char *out, size_t cap, double nm) {
    double nmm = nm * 0.001;
    if (g_units) snprintf(out, cap, "%d %s/%s", dint(nmm * 5.710147155), lang_tr("lbs"), lang_tr("in"));
    else snprintf(out, cap, "%d %s/%s", dint(nmm), lang_tr("N"), lang_tr("mm"));
}

static void damper_text(char *out, size_t cap, const GSet *s) {
    char unit[64];
    if (!g_damper) {
        snprintf(out, cap, "%d", s->cur + 1);
    } else if (g_units) {
        snprintf(unit, sizeof(unit), " %s/%s/%s", lang_tr("lbs"), lang_tr("in"), lang_tr("s"));
        ffix_cat(out, cap, gval(s) * 0.005710147155, 1, 0, unit);
    } else {
        snprintf(out, cap, "%d %s/%s/%s", dint(gval(s)), lang_tr("N"), lang_tr("m"), lang_tr("s"));
    }
}

static void split_text(char *out, size_t cap, double v) {
    char a[32], b[32];
    ffix(a, sizeof(a), 100.0 - 100.0 * v, 1, 4);
    ffix(b, sizeof(b), 100.0 * v, 1, 4);
    snprintf(out, cap, "%s:%s", a, b);
}

static void fuel_text(char *out, size_t cap, double litres, int plus) {
    char num[32], laps[32];
    if (g_units) ffix_cat(num, sizeof(num), litres * 0.2641720373, 1, 4, lang_tr("gal"));
    else snprintf(num, sizeof(num), "%d%s", dint(litres), lang_tr("L"));
    /* "N/A", "lap", "laps" through the dictionary (sub_5B6F70: the .svm the game writes in French says "(30tours )"). */
    if (!(g_lpl > 0)) {
        snprintf(laps, sizeof(laps), "(%s)", lang_tr("N/A"));
    } else {
        int n = (int)(litres * g_lpl);
        if (n == 1) snprintf(laps, sizeof(laps), "(1%s)", lang_tr("lap"));
        else snprintf(laps, sizeof(laps), "(%d%s)", n, lang_tr("laps"));
    }
    snprintf(out, cap, "%s%s %s", plus ? "+" : "", num, laps);
}

static void gear_text(const Garage *g, const Veh *v, int idx, char *out, size_t cap) {
    const GSet *s = &g->s[idx];
    int a = 0, b = 0;
    double r;
    char t1[32], t2[32];
    if (!s->present) {
        str_copy(out, cap, lang_tr("N/A"));
        return;
    }
    phys_gear_teeth(s->cur, &a, &b);
    r = overall_ratio(s->cur, g->s[G_FINAL].cur);
    ffix(t2, sizeof(t2), r, (v->flags & 4) || a == 0 ? 3 : 2, 0);
    if ((v->flags & 4) || a == 0) {
        snprintf(out, cap, "%2d/%2d (%s)", a, b, t2);
    } else {
        ffix(t1, sizeof(t1), (double)b / (double)a, 2, 0);
        snprintf(out, cap, "%s (%s)", t1, t2);
    }
}

static void final_text(const Garage *g, const Veh *v, char *out, size_t cap) {
    int a = 0, b = 0, bi = 0, bo = 0;
    phys_final_teeth(g->s[G_FINAL].cur, &a, &b);
    phys_bevel_teeth(&bi, &bo);
    if (!(v->flags & 4) && a != 0 && bi != 0) ffix_cat(out, cap, ((double)b * (double)bo) / ((double)a * (double)bi), 2, 0, ":1");
    else snprintf(out, cap, "%2d/%2d (%s %2d/%2d)", a, b, lang_tr("bevel"), bi, bo);
}

static void arb_text(const GSet *s, const Veh *v, char *out, size_t cap) {
    double x = gval(s);
    if (v->spring_arb) {
        if ((v->no_arb && s->cur == 0) || x * 0.001 == 0) str_copy(out, cap, lang_tr("Detached"));
        else rate_text(out, cap, x);
    } else {
        if ((v->no_arb && s->cur == 0) || 100.0 * x == 0) str_copy(out, cap, lang_tr("Detached"));
        else if (g_units) ffix_unit(out, cap, 100.0 * x * 0.3937007874, 3, 0, "in");
        else ffix_unit(out, cap, 100.0 * x, 2, 0, "cm");
    }
}

static void wheel_text(const Garage *g, const Veh *v, int idx, char *out, size_t cap) {
    int w = (idx - GEN_N) / WHEEL_K, k = (idx - GEN_N) % WHEEL_K;
    const GSet *s = &g->s[idx];
    double x = gval(s);
    switch (k) {
    case W_CAMBER: ffix_unit(out, cap, x * (180.0 / GAR_PI), 1, 0, "deg"); break;
    case W_PRESS:
        if (g_units) ffix_unit(out, cap, x * 0.1450377377, 1, 0, "psi");
        else snprintf(out, cap, "%d %s", dint(x), lang_tr("kPa"));
        break;
    case W_RIDE: {
        /* Wedge jacks the rear left: the front right and rear left read half of it (spec 2.3). */
        double wp = 0.5 * gval(&g->s[G_WEDGE]) * v->wedge_pushrod;
        if (w == 1) x -= wp;
        else if (w == 2) x += wp;
        length_text(out, cap, x, 1, 3);
        break;
    }
    case W_PACKER:
    case W_DISC: length_text(out, cap, x, 1, 3); break;
    case W_SPRING:
        if (x * 0.001 == 0) str_copy(out, cap, lang_tr("Detached"));
        else rate_text(out, cap, x);
        break;
    case W_RUBBER:
        if (s->cur == 0 || x == 0) str_copy(out, cap, lang_tr("Detached"));
        else rate_text(out, cap, x);
        break;
    case W_PAD: snprintf(out, cap, "%d", s->cur + 1); break;
    default: damper_text(out, cap, s); break;
    }
}

static void gtext(const Garage *g, const Veh *v, int idx, char *out, size_t cap) {
    const GSet *s = &g->s[idx];
    double x = gval(s);
    int f = v->flags;
    if (is_gear(idx)) {
        gear_text(g, v, idx, out, cap);
        return;
    }
    if (idx >= GEN_N) {
        wheel_text(g, v, idx, out, cap);
        return;
    }
    if (idx >= G_F3RD && idx < G_R3RD + 6) {
        int t = (idx - G_F3RD) % 6;
        if (t == T_PACKER) length_text(out, cap, x, 1, 3);
        else if (t == T_SPRING) {
            if (x * 0.001 == 0) str_copy(out, cap, lang_tr("Detached"));
            else rate_text(out, cap, x);
        } else {
            damper_text(out, cap, s);
        }
        return;
    }
    if (idx == G_REVERSE) {
        gear_text(g, v, idx, out, cap);
        return;
    }
    switch (idx) {
    case G_FUEL: fuel_text(out, cap, x, 0); break;
    case G_FCOMP:
    case G_RCOMP: {
        /* The compound's name through the dictionary ("Medium" is "Moyen" in the game's French .svm). */
        const char *name = phys_compound_name(s->cur);
        str_copy(out, cap, lang_compound(name && name[0] ? name : "Unknown"));
        break;
    }
    case G_CGRIGHT:
    case G_CGREAR:
    case G_BIAS: split_text(out, cap, x); break;
    case G_WEDGE: ffix_unit(out, cap, x, 2, 0, "turns"); break;
    case G_FARB:
    case G_RARB: arb_text(s, v, out, cap); break;
    case G_FTOE:
    case G_RTOE: ffix_unit(out, cap, x * (180.0 / GAR_PI), 2, 0, "deg"); break;
    case G_LFLARE:
    case G_RFLARE:
        if (f & 128) snprintf(out, cap, "%d", s->cur + 1);
        else length_text(out, cap, x, 1, 2);
        break;
    case G_LCASTER:
    case G_RCASTER:
    case G_STEER: ffix_unit(out, cap, x * (180.0 / GAR_PI), 1, 0, "deg"); break;
    case G_LTRACK:
    case G_RTRACK: length_text(out, cap, x, 1, 3); break;
    case G_FW:
    case G_DUCT:
    case G_PRELOAD:
    case G_BOOST: snprintf(out, cap, "%d", s->cur + 1); break;
    case G_RW:
        if (f & 1) snprintf(out, cap, "%d", s->cur + 1);
        else snprintf(out, cap, "%d %s", dint(x), lang_tr("deg"));
        break;
    case G_RADIATOR:
        if (f & 2) snprintf(out, cap, "%d", s->cur + 1);
        else snprintf(out, cap, "%d%%", dint(100.0 - x));
        break;
    case G_BPRESS:
    case G_HBPRESS:
    case G_PUMP:
    case G_POWER:
    case G_COAST: snprintf(out, cap, "%d%%", dint(100.0 * x)); break;
    case G_SPLIT:
        if (g_drive == 1) split_text(out, cap, x);
        else split_text(out, cap, g_drive == 2 ? 0.0 : 1.0);
        break;
    case G_REV:
        if (!v->rev_ok) str_copy(out, cap, lang_tr("N/A"));
        else thousands(out, cap, dint(x * (30.0 / GAR_PI)));
        break;
    case G_EBMAP:
    case G_STOPS: snprintf(out, cap, "%d", s->cur); break;
    case G_FINAL: final_text(g, v, out, cap); break;
    default:
        if (idx >= G_STOP1 && idx < G_STOP1 + 3) {
            if (g->s[G_STOPS].cur < idx - G_STOP1 + 1) str_copy(out, cap, lang_tr("N/A"));
            else fuel_text(out, cap, x, g_rel);
        } else {
            ffix(out, cap, x, 2, 0);
        }
        break;
    }
}

/* ---------- the .svm files (spec 6.2, 6.3) ---------- */

typedef struct Buf {
    char *p;
    size_t n, cap;
} Buf;

static void bput(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void bput(Buf *b, const char *fmt, ...) {
    va_list ap;
    int n;
    if (b->cap - b->n < 512) {
        b->cap = b->cap ? b->cap * 2 : 8192;
        b->p = xrealloc(b->p, b->cap);
    }
    va_start(ap, fmt);
    n = vsnprintf(b->p + b->n, b->cap - b->n, fmt, ap);
    va_end(ap);
    if (n > 0) b->n += (size_t)n < b->cap - b->n ? (size_t)n : b->cap - b->n - 1;
}

static void svm_setting(Buf *b, const Garage *g, const Veh *v, int idx, const char *name) {
    char text[48];
    const GSet *s = &g->s[idx];
    if (!s->present) return;
    gtext(g, v, idx, text, sizeof(text));
    if (idx == G_FCOMP || idx == G_RCOMP) {
        /* The written .svm keeps the game's text of a compound (the dictionary's), whatever ~Rain Tyre Name shows. */
        const char *cname = phys_compound_name(s->cur);
        str_copy(text, sizeof(text), lang_tr(cname && cname[0] ? cname : "Unknown"));
    }
    bput(b, "%s%sSetting=%d//%s\r\n", s->cur == s->factory ? "//" : "", name, s->cur, text);
}

/* Upgrade levels of the player's car, from the physics' merged HDV ("l0,l1,..."), the installed ones otherwise. */
static int up_levels(int *levels, int cap) {
    const char *p = phys_setting_levels();
    int n = 0;
    while (p && *p && n < cap) {
        levels[n++] = atoi(p);
        p = strchr(p, ',');
        if (p) p++;
    }
    while (n < g_up_n && n < cap) levels[n++] = 0;
    return n;
}

/* UpgradeSetting=(a,b): the vehicle's upgrade code (sub_5B77B0 -> sub_47FB50 -> sub_585CE0; spec_physique_inventaire
   3.5): each type's level in the upgrade file's order, in as many bits as its levels need (upfile_code_bits), from bit 0
   of a; a type whose bits would pass the 64th ends it. */
static void up_code(const int *levels, int n, unsigned *a, unsigned *b) {
    unsigned long long code = 0;
    int i, bit = 0;
    for (i = 0; i < g_up_n; i++) {
        int nb = upfile_code_bits(g_up_levels[i]);
        if (bit + nb > 64) break;
        code |= (unsigned long long)((i < n ? levels[i] : 0) & ((1 << nb) - 1)) << bit;
        bit += nb;
    }
    *a = (unsigned)(code & 0xffffffffu);
    *b = (unsigned)(code >> 32);
}

static char *svm_text(const Garage *g, const Veh *v) {
    static const int general[] = {G_CGRIGHT, G_CGREAR, G_WEDGE, G_FCOMP, G_RCOMP, G_FUEL, G_STOPS, G_STOP1, G_STOP1 + 1, G_STOP1 + 2};
    static const int susp[] = {G_FARB, G_RARB, G_FTOE, G_RTOE, G_LCASTER, G_RCASTER, G_LTRACK, G_RTRACK, 16, 17, 18, 19, 20, 21,
                               22, 23, 24, 25, 26, 27};
    static const int controls[] = {G_STEER, G_BIAS, G_BPRESS, G_HBPRESS};
    static const int wheel_order[WHEEL_K] = {W_CAMBER, W_PRESS, W_PACKER, W_SPRING, W_RUBBER, W_RIDE, W_SBUMP, W_FBUMP, W_SREB, W_FREB, W_DISC, W_PAD};
    static const char *const basic[4] = {"Downforce", "Balance", "Ride", "Gearing"};
    Buf b = {0, 0, 0};
    size_t i;
    int w, k, written = 0;
    char num[48];
    if (g_veh_path[0]) {
        int levels[32], n = up_levels(levels, 32);
        unsigned a, c;
        char rel[320], *p;
        const char *path = g_veh_path;
        size_t rl = strlen(g_root);
        if (rl && strncasecmp(path, g_root, rl) == 0) {
            path += rl;
            while (*path == '/' || *path == '\\') path++;
        }
        str_copy(rel, sizeof(rel), path);
        for (p = rel; *p; p++) *p = *p == '/' ? '\\' : (char)toupper((unsigned char)*p);
        up_code(levels, n, &a, &c);
        bput(&b, "VehicleClassSetting=\"%s\"\r\nUpgradeSetting=(%d,%d)\r\n//VEH=%s\r\n//UpgradeClass=\r\n", g_veh_class, (int)a, (int)c, rel);
        for (k = 0; k < g_up_n; k++) bput(&b, "//%s=%d\r\n", g_up_type[k], k < n ? levels[k] : 0);
        bput(&b, "//Note: settings commented out if using the default\r\n\r\n");
    }
    bput(&b, "[GENERAL]\r\n");
    {
        size_t nl = strlen(g->notes), at = 0;
        do {
            bput(&b, "Notes=\"%.128s\"\r\n", g->notes + at);
            at += 128;
        } while (at < nl);
    }
    bput(&b, "Symmetric=%d\r\n", g->symmetric ? 1 : 0);
    for (i = 0; i < sizeof(general) / sizeof(general[0]); i++) svm_setting(&b, g, v, general[i], k_gen[general[i]].name);
    bput(&b, "\r\n[LEFTFENDER]\r\n");
    svm_setting(&b, g, v, G_LFLARE, "FenderFlare");
    bput(&b, "\r\n[RIGHTFENDER]\r\n");
    svm_setting(&b, g, v, G_RFLARE, "FenderFlare");
    bput(&b, "\r\n[FRONTWING]\r\n");
    svm_setting(&b, g, v, G_FW, "FW");
    bput(&b, "\r\n[REARWING]\r\n");
    svm_setting(&b, g, v, G_RW, "RW");
    bput(&b, "\r\n[BODYAERO]\r\n");
    svm_setting(&b, g, v, G_RADIATOR, "Radiator");
    svm_setting(&b, g, v, G_DUCT, "BrakeDuct");
    bput(&b, "\r\n[SUSPENSION]\r\n");
    for (i = 0; i < sizeof(susp) / sizeof(susp[0]); i++) svm_setting(&b, g, v, susp[i], k_gen[susp[i]].name);
    bput(&b, "\r\n[CONTROLS]\r\n");
    for (i = 0; i < sizeof(controls) / sizeof(controls[0]); i++) svm_setting(&b, g, v, controls[i], k_gen[controls[i]].name);
    bput(&b, "\r\n[ENGINE]\r\n");
    for (i = G_REV; i <= G_EBMAP; i++) svm_setting(&b, g, v, (int)i, k_gen[i].name);
    bput(&b, "\r\n[DRIVELINE]\r\n");
    svm_setting(&b, g, v, G_FINAL, "FinalDrive");
    svm_setting(&b, g, v, G_REVERSE, "Reverse");
    for (k = 0; k < PHYS_GEARS_MAX; k++) {
        /* Gears are never commented; the written steps never go down (spec 6.2). The game writes Gear1Setting to
           Gear7Setting; the engine's gears past the seventh follow as Gear8Setting and up. */
        const GSet *s = &g->s[gear_idx(k + 1)];
        char text[48];
        if (!s->present) continue;
        if (s->cur > written) written = s->cur;
        gtext(g, v, gear_idx(k + 1), text, sizeof(text));
        bput(&b, "Gear%dSetting=%d//%s\r\n", k + 1, written, text);
    }
    for (i = G_PUMP; i <= G_SPLIT; i++) svm_setting(&b, g, v, (int)i, k_gen[i].name);
    for (w = 0; w < 4; w++) {
        bput(&b, "\r\n[%s]\r\n", k_corner_sec[w]);
        for (k = 0; k < WHEEL_K; k++) svm_setting(&b, g, v, WIDX(w, wheel_order[k]), k_wheel_name[wheel_order[k]]);
    }
    bput(&b, "\r\n[BASIC]\r\n");
    for (k = 0; k < 4; k++) {
        ffix(num, sizeof(num), g->basic[k], 6, 0);
        bput(&b, "%s=%s\r\n", basic[k], num);
    }
    bput(&b, "Custom=%d\r\n\r\n", g->custom ? 1 : 0);
    return b.p;
}

/* Index of a "<name>Setting" line of a section, or -1. */
static int svm_index(const char *sec, const char *name) {
    int i, w;
    for (w = 0; w < 4; w++) {
        if (strcasecmp(sec, k_corner_sec[w]) != 0) continue;
        for (i = 0; i < WHEEL_K; i++) {
            if (strcasecmp(name, k_wheel_name[i]) == 0) return WIDX(w, i);
        }
        return -1;
    }
    if (strcasecmp(sec, "SUSPENSION") == 0) {
        if (strcasecmp(name, "LeftFenderFlare") == 0) return G_LFLARE;
        if (strcasecmp(name, "RightFenderFlare") == 0) return G_RFLARE;
    }
    for (i = 0; i < GEN_N; i++) {
        if (strcasecmp(sec, k_gen[i].sec) == 0 && strcasecmp(name, k_gen[i].name) == 0) return i;
    }
    if (strcasecmp(sec, "DRIVELINE") == 0 && strncasecmp(name, "Gear", 4) == 0 && isdigit((unsigned char)name[4])) {
        /* Gear8 and up: the engine's gears past the seventh. */
        char *end;
        long n = strtol(name + 4, &end, 10);
        if (!*end && n >= 8 && n <= PHYS_GEARS_MAX) return gear_idx((int)n);
    }
    return -1;
}

static int starts_ci(const char *s, const char *prefix) {
    return strncasecmp(s, prefix, strlen(prefix)) == 0;
}

/* Every line holding "=" (comments removed) names a ...SETTING before its first "=", or starts with NOTES=,
   DOWNFORCE=, BALANCE=, RIDE=, GEARING=, CUSTOM= or SYMMETRIC=; otherwise the whole file is refused (spec 6.3). */
static int svm_legal(const char *text) {
    char line[512];
    const char *p = text;
    static const char *const ok[7] = {"NOTES=", "DOWNFORCE=", "BALANCE=", "RIDE=", "GEARING=", "CUSTOM=", "SYMMETRIC="};
    while (*p) {
        char *eq, *s, *e;
        int k, good = 0;
        p = next_text_line(p, line, sizeof(line));
        cut_comment(line);
        eq = strchr(line, '=');
        if (!eq) continue;
        s = line;
        while (*s == ' ' || *s == '\t') s++;
        for (k = 0; k < 7; k++) {
            if (starts_ci(s, ok[k])) good = 1;
        }
        e = eq;
        while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
        if (e - s >= 7 && strncasecmp(e - 7, "SETTING", 7) == 0) good = 1;
        if (!good) return 0;
    }
    return 1;
}

/* A .svm read over the object in setting mode (spec 6.3): "...Setting" lines (nearest step, bounded to the car's
   range), Notes, Symmetric and [BASIC]; then every rule, locked and absent settings back to the factory. */
static int svm_parse(Garage *g, const Veh *v, const char *text) {
    char line[512], sec[32] = "";
    const char *p = text;
    int notes = 0;
    if (!svm_legal(text)) return 0;
    while (*p) {
        char *eq, *key, *val, *s;
        p = next_text_line(p, line, sizeof(line));
        if (!trim(line)[0]) {
            /* An empty line closes the section, as in the HDV reader; a line holding only a comment does not. */
            sec[0] = 0;
            continue;
        }
        cut_comment(line);
        s = trim(line);
        if (!s[0]) continue;
        if (s[0] == '[') {
            char *close = strchr(s, ']');
            if (close) *close = 0;
            str_copy(sec, sizeof(sec), s + 1);
            continue;
        }
        eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        key = trim(s);
        val = eq + 1;
        if (strcasecmp(sec, "BASIC") == 0) {
            static const char *const names[4] = {"Downforce", "Balance", "Ride", "Gearing"};
            int k;
            for (k = 0; k < 4; k++) {
                if (strcasecmp(key, names[k]) == 0) g->basic[k] = fmin(1.0, fmax(0.0, atof(val)));
            }
            if (strcasecmp(key, "Custom") == 0) g->custom = atoi(val) != 0;
            continue;
        }
        if (strcasecmp(key, "Notes") == 0) {
            char *q = trim(val);
            size_t n = strlen(g->notes);
            if (!notes) g->notes[0] = 0, n = 0;
            notes = 1;
            str_copy(g->notes + n, sizeof(g->notes) - n, q);
            continue;
        }
        if (strcasecmp(key, "Symmetric") == 0) {
            g->symmetric = atoi(val) != 0;
            continue;
        }
        {
            size_t n = strlen(key);
            char name[64];
            int idx;
            if (n <= 7 || strcasecmp(key + n - 7, "Setting") != 0 || n - 7 >= sizeof(name)) continue;
            memcpy(name, key, n - 7);
            name[n - 7] = 0;
            idx = svm_index(sec, name);
            if (idx < 0) continue;
            g->s[idx].cur = clampc(&g->s[idx], dint(atof(val)));
        }
    }
    rules(g, v, -1);
    return 1;
}

/* ---------- monitor object: build, physics, files ---------- */

static void join(char *out, size_t cap, const char *a, const char *b) {
    snprintf(out, cap, "%s/%s", a, b);
}

static void settings_dir(char *out, size_t cap) {
    join(out, cap, g_userdir, "Settings");
}

/* Relative Fuel Strategy (spec 1.3): the stops' ranges go down to 0, the step index unchanged. */
static void relative_fuel(Garage *g) {
    int k;
    for (k = 0; k < 3; k++) {
        GSet *s = &g->s[G_STOP1 + k];
        s->count += dint(s->min / fmax(s->step, 0.001));
        if (s->count < 1) s->count = 1;
        s->min = 0;
    }
}

/* The vehicle's files read again into an object: every range and step from the factory (spec 6.4 step 2). */
static void build(Garage *g, Veh *v) {
    int i;
    veh_read(v);
    trk_sync();
    gar_from_phys(g, v, 1);
    if (settings_value("Relative Fuel Strategy", 0) != 0) relative_fuel(g);
    rules(g, v, -1);
    for (i = 0; i < SET_ALL; i++) g->s[i].factory = g->s[i].cur;
}

static void read_units(void) {
    int u = settings_value("Measurement Units", 0) != 0, d = settings_value("Damper Units", 0) != 0;
    int sp = settings_value("Speed Units", 1) != 0, r = settings_value("Relative Fuel Strategy", 0) != 0;
    int h = settings_value("Horizontal Tire Temps", 1) != 0;
    if (u != g_units || d != g_damper || sp != g_speed || r != g_rel || h != g_horiz) g_dirty = 1;
    g_units = u;
    g_damper = d;
    g_speed = sp;
    g_rel = r;
    g_horiz = h;
}

/* Laps per litre: 1 / (PlayerFuelMult x FuelEstimate x FuelConsumption x FuelUse x Fuel Consumption Multiplier), 0
   when the product is 0 (spec_stands 3.1; spec_garage_moniteur 2.3: NSC 83 L at Orchard Lake Oval, 34 laps). */
static void read_laps(void) {
    double est = phys_hdv("ENGINE", "FuelEstimate", 0, -1.0f), d;
    if (!(est > 0)) est = phys_engine("FuelEstimate", 0, 1.0f);
    d = g_trk.fuel_mult * est * phys_engine("FuelConsumption", 0, 0) * g_trk.fuel_use * settings_value("Fuel Consumption Multiplier", 1.0f);
    g_lpl = d > 0 ? 1.0 / d : 0;
}

static void refresh(void) {
    int i;
    if (!g_dirty) return;
    for (i = 0; i < SET_ALL; i++) {
        if (i >= G_GEAR8 && !g_gar.s[i].present) {
            /* An engine's gear the car does not have: nothing shows it. */
            g_txt[i][0] = 0;
            g_live[i] = 0;
            continue;
        }
        gtext(&g_gar, &g_veh, i, g_txt[i], sizeof(g_txt[i]));
        g_live[i] = (unsigned char)(context_allows(i) && survives(&g_gar, &g_veh, i));
    }
    g_dirty = 0;
}

/* The car is prepared from the garage's setup as the game does: the .svm text read in setting mode over the vehicle's
   files (spec 7.1), the steps given to the physics. */
static void to_physics(const char *text) {
    static Garage t;
    Veh v;
    if (phys_setting_count() <= 0) return;
    veh_read(&v);
    gar_from_phys(&t, &v, 1);
    if (svm_parse(&t, &v, text)) push_phys(&t);
    phys_apply_settings();
}

static void changed_now(void) {
    char *text;
    g_dirty = 1;
    text = svm_text(&g_gar, &g_veh);
    to_physics(text);
    free(text);
}

static int file_exists(const char *path) {
#ifndef PHYS_HARNESS
    PlatStat st;
    return plat_stat(path, &st) == 0 && !st.is_dir;
#else
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != 0;
#endif
}

/* The folder that holds the port's UserData for the game folder root (plat_own_root: the game folder itself on the
   Vita, run/ on the PC but in an Open-rFactor copy; the harness has no platform layer: the game folder). */
static const char *user_root(const char *root) {
#ifndef PHYS_HARNESS
    return plat_own_root(root);
#else
    return root;
#endif
}

/* A whole file: on the Vita through write_file (a .tmp put in place: a setup is never left half written). */
static int write_text(const char *path, const char *text) {
#ifndef PHYS_HARNESS
    return write_file(path, text, strlen(text));
#else
    FILE *f = fopen(path, "wb");
    size_t n = strlen(text);
    int ok;
    if (!f) return 0;
    ok = fwrite(text, 1, n, f) == n;
    fclose(f);
    return ok;
#endif
}

void garage_prepare_car(void) {
    char path[PATH_CAP], *text;
    if (!g_ready) return;
    text = svm_text(&g_gar, &g_veh);
    if (g_userdir[0]) {
        /* After a write the setup is no longer modified (spec 6.2), tempGarage.svm included. */
        join(path, sizeof(path), g_userdir, "tempGarage.svm");
        if (write_text(path, text)) g_gar.modified = 0;
    }
    to_physics(text);
    free(text);
}

/* An AI car's setup file (sub_5B91C0, sub_5BBAD0 as landmarks), read in setting mode over the factory setup of the
   vehicle being read, as the player's: the steps go to its settings, the physics applies them after. 0 when the file
   cannot be read or is refused (the vehicle keeps the HDV's setup). */
int garage_vehicle_setup(const char *path) {
    static Garage t;
    Veh v;
    uint8_t *data = 0;
    size_t size = 0;
    int ok;
    if (!path || !path[0] || phys_setting_count() <= 0 || !read_file(path, &data, &size) || !data) return 0;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    veh_read(&v);
    trk_sync();
    gar_from_phys(&t, &v, 1);
    ok = svm_parse(&t, &v, (const char *)data);
    if (ok) push_phys(&t);
    free(data);
    return ok;
}

void garage_rules_vehicle(void) {
    static Garage t;
    Veh v;
    int i;
    veh_read(&v);
    trk_sync();
    gar_from_phys(&t, &v, 0);
    for (i = 0; i < SET_ALL; i++) t.s[i].factory = t.s[i].cur;
    rules(&t, &v, -1);
    push_phys(&t);
}

/* ---------- setup folders and files (spec 6.1, 6.5, 6.6) ---------- */

#define FOLDERS_MAX 256
#define FILES_MAX 160
static char g_folders[FOLDERS_MAX][96];
/* The menus' answers (garage_set_sources) and the journal lines not yet taken (garage_take_log). */
static const char *(*g_class_fn)(void);
static int (*g_tracks_fn)(GarageTrack *out, int cap);
static char g_log[4][240];
static int g_log_n;

static void garage_log(const char *fmt, ...) {
    va_list ap;
    if (g_log_n >= 4) return;
    va_start(ap, fmt);
    vsnprintf(g_log[g_log_n++], sizeof(g_log[0]), fmt, ap);
    va_end(ap);
}

static uint64_t now_us(void) {
#ifndef PHYS_HARNESS
    return thread_now_us();
#else
    return 0;
#endif
}
static int g_folder_n, g_folder_pick = -1;
static char g_files[FILES_MAX][96];  /* file names */
static char g_rows[FILES_MAX][128];  /* row texts */
static int g_file_n, g_file_pick = -1;
static int g_relevant = -1;

/* The save dialog's name is the text of its box (textinput.c), typed with the Vita's keyboard; the PC harness keeps
   it here. */
#ifndef PHYS_HARNESS
#include "nav.h"
#include "textinput.h"
#define SAVE_BOX "TEXTINPUT_GARAGE_SAVEFILE"
static const char *save_name(void) {
    return textinput_text(SAVE_BOX);
}
static void set_save_name(const char *name) {
    textinput_set(SAVE_BOX, name);
}
#else
static char g_save_name[128];
static const char *save_name(void) {
    return g_save_name;
}
static void set_save_name(const char *name) {
    str_copy(g_save_name, sizeof(g_save_name), name);
}
#endif

static void files_scan(void);

static int cmp_ci(const void *a, const void *b) {
    return strcasecmp((const char *)a, (const char *)b);
}

static int is_dir(const char *path) {
    char *names = 0;
    int n = dir_list(path, &names);
    free(names);
    return n >= 0;
}

static void folders_scan(void) {
    char dir[PATH_CAP], *names = 0;
    const char *p;
    int n, i;
    g_folder_n = 0;
    settings_dir(dir, sizeof(dir));
    n = dir_list(dir, &names);
    for (i = 0, p = names; i < n && p && g_folder_n < FOLDERS_MAX; i++, p += strlen(p) + 1) {
        char sub[PATH_CAP];
        if (p[0] == '.') continue;
        join(sub, sizeof(sub), dir, p);
        if (!is_dir(sub)) continue;
        str_copy(g_folders[g_folder_n++], sizeof(g_folders[0]), p);
    }
    free(names);
    qsort(g_folders, (size_t)g_folder_n, sizeof(g_folders[0]), cmp_ci);
    if (g_folder_pick >= g_folder_n) g_folder_pick = -1;
}

static int folder_find(const char *name) {
    int i;
    for (i = 0; i < g_folder_n; i++) {
        if (strcasecmp(g_folders[i], name) == 0) return i;
    }
    return -1;
}

static void copy_file(const char *from, const char *to) {
    uint8_t *data = 0;
    size_t size = 0;
    if (!read_file(from, &data, &size)) return;
#ifndef PHYS_HARNESS
    write_file(to, data, size);
#else
    {
        FILE *f = fopen(to, "wb");
        if (f) {
            fwrite(data, 1, size, f);
            fclose(f);
        }
    }
#endif
    free(data);
}

/* A setup file's name in a Settings folder: its name without ".svm" through the dictionary, ".svm" after
   (sub_5BBFF0). */
static void translated_svm(const char *name, char *out, size_t cap) {
    char base[PATH_CAP];
    size_t l = strlen(name);
    if (l >= 4 && strcasecmp(name + l - 4, ".svm") == 0) l -= 4;
    snprintf(base, sizeof(base), "%.*s", (int)l, name);
    snprintf(out, cap, "%s.svm", lang_tr(base));
}

/* The SettingsCopy files of a GDB (other than the current track's, read by trk_sync). */
static int gdb_copies(const char *gdb, char copy[][96], int cap) {
    uint8_t *data = 0;
    size_t size = 0;
    const char *p;
    char line[320];
    int n = 0;
    if (!read_file(gdb, &data, &size)) return 0;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    for (p = (const char *)data; *p && n < cap;) {
        char *eq;
        p = next_text_line(p, line, sizeof(line));
        cut_comment(line);
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        if (strcasecmp(trim(line), "SettingsCopy") == 0) str_copy(copy[n++], sizeof(copy[0]), trim(eq + 1));
    }
    free(data);
    return n;
}

static int gal_set(const char *file, const char *track, int replace);
static void gal_file(const char *folder, const char *name, char *out, size_t cap);

/* The Settings folders at a track's load (sub_5BC730 → sub_5BBFF0), after the vehicles are loaded: for every track of
   the mod's list, its folder (the key in title case, through the dictionary) is made when missing, and a folder just
   made receives the .svm files of the GDB's folder. The SettingsCopy files of the GDB (taken in UserData/, each under
   its name through the dictionary) come only when the player's Settings folder itself was just made, and, with Find
   Default Setup, for the current track: its first SettingsCopy becomes the favourite of the track and the player's
   vehicle classes when the .gal has none (copied then), and the others are copied only on a new Settings folder. */
static void settings_folders(void) {
    static GarageTrack list[512];
    char dir[PATH_CAP], users[PATH_CAP];
    int n, i, made_base, made = 0, find_default;
    uint64_t t0;
    if (!g_userdir[0]) return;
    t0 = now_us();
    trk_sync();
    settings_dir(dir, sizeof(dir));
    made_base = MAKE_DIR(dir) == 0;
    snprintf(users, sizeof(users), "%s/UserData", user_root(g_root));
    find_default = settings_value("Find Default Setup", 0) != 0;
    folders_scan();
    n = g_tracks_fn ? g_tracks_fn(list, (int)(sizeof(list) / sizeof(list[0]))) : 0;
    if (n <= 0 && g_trk.gdb[0]) {
        /* Without the menus (the harness): the current track alone. */
        list[0].gdb = g_trk.gdb;
        list[0].folder = g_trk.key;
        n = 1;
    }
    for (i = 0; i < n; i++) {
        char key[96], folder[96], sub[PATH_CAP], copy[8][96];
        int current = strcmp(list[i].gdb, g_trk.gdb) == 0, copies, k;
        if (list[i].folder && list[i].folder[0]) str_copy(key, sizeof(key), list[i].folder);
        else track_name(list[i].gdb, key, sizeof(key));
        folder_name(key, folder, sizeof(folder));
        join(sub, sizeof(sub), dir, folder);
        if (folder_find(folder) < 0 && MAKE_DIR(sub) == 0) {
            char gdb_dir[PATH_CAP], *names = 0;
            const char *p;
            int nn, j;
            made++;
            if (g_folder_n < FOLDERS_MAX) str_copy(g_folders[g_folder_n++], sizeof(g_folders[0]), folder);
            parent_of(list[i].gdb, gdb_dir, sizeof(gdb_dir));
            nn = dir_list(gdb_dir, &names);
            for (j = 0, p = names; j < nn && p; j++, p += strlen(p) + 1) {
                size_t l = strlen(p);
                char from[PATH_CAP], to[PATH_CAP], name[PATH_CAP];
                if (l < 4 || strcasecmp(p + l - 4, ".svm") != 0) continue;
                join(from, sizeof(from), gdb_dir, p);
                translated_svm(p, name, sizeof(name));
                join(to, sizeof(to), sub, name);
                copy_file(from, to);
            }
            free(names);
        }
        if (!made_base && !(find_default && current)) continue;
        if (current) {
            copies = g_trk.copies;
            for (k = 0; k < copies; k++) str_copy(copy[k], sizeof(copy[0]), g_trk.copy[k]);
        } else {
            copies = gdb_copies(list[i].gdb, copy, 8);
        }
        for (k = 0; k < copies; k++) {
            char from[PATH_CAP], to[PATH_CAP], name[PATH_CAP];
            join(from, sizeof(from), users, copy[k]);
            translated_svm(copy[k], name, sizeof(name));
            join(to, sizeof(to), sub, name);
            if (find_default && current && k == 0) {
                char file[PATH_CAP];
                gal_file(folder, name, file, sizeof(file));
                if (gal_set(file, key, 0) == 0) copy_file(from, to);
                if (!made_base) break;
            } else {
                copy_file(from, to);
            }
        }
    }
    if (made) folders_scan();
    garage_log("prof garage: Settings folders of %d tracks, %d made%s, %.2f ms", n, made, made_base ? " (Settings made)" : "",
               (double)(now_us() - t0) / 1000.0);
}

int garage_relevant_only(void) {
    if (g_relevant < 0) g_relevant = settings_value("Relevant Setups Only", 1) != 0;
    return g_relevant;
}

void garage_set_relevant_only(int on) {
    g_relevant = on != 0;
    files_scan();
}

/* Upgrade types of the car whose level differs from a file's UpgradeSetting=(a,b), decoded as the game decodes a code
   (sub_5866F0: each level held under its type's last; a type past the code's end at level 0). */
static int up_differs(unsigned a, unsigned b) {
    int levels[32], n = up_levels(levels, 32), i, bit = 0, diff = 0;
    unsigned long long code = ((unsigned long long)b << 32) | a;
    for (i = 0; i < g_up_n; i++) {
        int nb = upfile_code_bits(g_up_levels[i]), lv = 0, top = g_up_levels[i] - 1 > 0 ? g_up_levels[i] - 1 : 0;
        if (bit + nb <= 64) lv = (int)((code >> bit) & (unsigned long long)((1 << nb) - 1));
        if (lv > top) lv = top;
        if (lv != (i < n ? levels[i] : 0)) diff++;
        bit += nb;
    }
    return diff;
}

static void files_scan(void) {
    char dir[PATH_CAP], *names = 0;
    const char *p;
    int n, i;
    g_file_n = 0;
    if (g_folder_pick < 0 || g_folder_pick >= g_folder_n) return;
    settings_dir(dir, sizeof(dir));
    {
        char tmp[400];
        join(tmp, sizeof(tmp), dir, g_folders[g_folder_pick]);
        str_copy(dir, sizeof(dir), tmp);
    }
    n = dir_list(dir, &names);
    for (i = 0, p = names; i < n && p && g_file_n < FILES_MAX; i++, p += strlen(p) + 1) {
        size_t l = strlen(p);
        if (l < 5 || strcasecmp(p + l - 4, ".svm") != 0 || l - 4 >= sizeof(g_files[0])) continue;
        str_copy(g_files[g_file_n++], sizeof(g_files[0]), p);
    }
    free(names);
    qsort(g_files, (size_t)g_file_n, sizeof(g_files[0]), cmp_ci);
    {
        /* Each row: name, then [n] (upgrade types that differ, 1 to 9, + past) or N/A for another class, hidden
           with Relevant Setups Only (spec 6.5). */
        int out = 0;
        for (i = 0; i < g_file_n; i++) {
            char path[PATH_CAP], first[256] = "", second[256] = "", name[96], cls[128] = "";
            uint8_t *data = 0;
            size_t size = 0;
            int same = 0, diff = 0;
            join(path, sizeof(path), dir, g_files[i]);
            if (read_file(path, &data, &size)) {
                const char *q;
                data = xrealloc(data, size + 1);
                data[size] = 0;
                q = next_text_line((const char *)data, first, sizeof(first));
                next_text_line(q, second, sizeof(second));
                free(data);
            }
            if (starts_ci(first, "VehicleClassSetting=")) {
                const char *c = first + 20;
                char *e;
                if (*c == '"') c++;
                str_copy(cls, sizeof(cls), c);
                e = strchr(cls, '"');
                if (e) *e = 0;
                c = cls;
                if (starts_ci(c, "NO_AI")) c += 5;
                same = strcasecmp(c, g_veh_class) == 0;
            }
            if (starts_ci(second, "UpgradeSetting=")) {
                long a = 0, b = 0;
                sscanf(second + 15, " (%ld , %ld", &a, &b);
                diff = up_differs((unsigned)a, (unsigned)b);
            }
            if (!same && garage_relevant_only()) continue;
            str_copy(name, sizeof(name), g_files[i]);
            name[strlen(name) - 4] = 0;
            if (!same) snprintf(g_rows[out], sizeof(g_rows[0]), "%s\tN/A", name);
            else if (diff > 9) snprintf(g_rows[out], sizeof(g_rows[0]), "%s\t[+]", name);
            else if (diff > 0) snprintf(g_rows[out], sizeof(g_rows[0]), "%s\t[%d]", name, diff);
            else snprintf(g_rows[out], sizeof(g_rows[0]), "%s\t", name);
            if (out != i) str_copy(g_files[out], sizeof(g_files[0]), g_files[i]);
            out++;
        }
        g_file_n = out;
    }
    if (g_file_pick >= g_file_n) g_file_pick = g_file_n ? g_file_n - 1 : -1;
}

int garage_folder_count(void) {
    return g_folder_n;
}

const char *garage_folder_name(int index) {
    return index >= 0 && index < g_folder_n ? g_folders[index] : "";
}

int garage_folder_picked(void) {
    return g_folder_pick;
}

void garage_pick_folder(int index) {
    if (index < 0 || index >= g_folder_n) return;
    g_folder_pick = index;
    g_file_pick = -1;
    files_scan();
}

int garage_file_count(void) {
    return g_file_n;
}

const char *garage_file_row(int index) {
    return index >= 0 && index < g_file_n ? g_rows[index] : "";
}

int garage_file_picked(void) {
    return g_file_pick;
}

void garage_pick_file(int index) {
    if (index >= 0 && index < g_file_n) g_file_pick = index;
}

static int picked_path(char *out, size_t cap) {
    char dir[PATH_CAP];
    if (g_folder_pick < 0 || g_folder_pick >= g_folder_n || g_file_pick < 0 || g_file_pick >= g_file_n) return 0;
    settings_dir(dir, sizeof(dir));
    snprintf(out, cap, "%s/%s/%s", dir, g_folders[g_folder_pick], g_files[g_file_pick]);
    return 1;
}

/* A setup dragged with the mouse ("Garage Setting File", spec_pages_osc T8, spec_replay 14) and dropped on a folder
   of the list (sub_4CFD90): <Settings>\<that folder>\<name>.svm, when it is not the picked file itself, is removed then
   made a copy of the picked file; on Delete (sub_4D0010): the picked file is removed at once, its .gal entries with it.
   1 when a file changed. */
static void gal_load(void);
static void gal_forget(const char *file);

int garage_drop_folder(int folder, const char *name) {
    char dir[PATH_CAP], from[PATH_CAP], to[PATH_CAP];
    if (folder < 0 || folder >= g_folder_n || !name || !name[0] || !picked_path(from, sizeof(from))) return 0;
    settings_dir(dir, sizeof(dir));
    snprintf(to, sizeof(to), "%s/%s/%s.svm", dir, g_folders[folder], name);
    if (strcasecmp(from, to) == 0) return 0;
    remove(to);
    copy_file(from, to);
    files_scan();
    return 1;
}

int garage_drop_delete(void) {
    char path[PATH_CAP], file[PATH_CAP];
    if (!picked_path(path, sizeof(path)) || remove(path) != 0) return 0;
    gal_file(g_folders[g_folder_pick], g_files[g_file_pick], file, sizeof(file));
    gal_load();
    gal_forget(file);
    g_file_pick = -1;
    files_scan();
    return 1;
}

/* ---------- setups from the network (spec_multijoueur 6.3) ---------- */

/* The received setups' folder (sub_5B9130): the player's Settings folder + "Received" through the dictionary. The
   dictionary's text is in the game's code page (850: French "Reçu" holds 0x87); the port's paths are UTF-8, so its bytes
   from 128 up are given as their characters (the game hands the bytes to Windows' ANSI functions as they are). */
static void received_name(char *out, size_t cap) {
    const char *t = lang_tr("Received");
    size_t o = 0;
    for (; *t && o + 4 < cap; t++) {
        unsigned char c = (unsigned char)*t;
#ifndef PHYS_HARNESS
        unsigned u = c < 128 ? c : cp850_to_unicode(c);
#else
        unsigned u = c < 128 ? c : '_';
#endif
        if (u < 32 || strchr("<>:\"/\\|?*", (int)(u < 128 ? u : 'a'))) u = '_';
        if (u < 0x80) {
            out[o++] = (char)u;
        } else if (u < 0x800) {
            out[o++] = (char)(0xC0 | (u >> 6));
            out[o++] = (char)(0x80 | (u & 0x3F));
        } else {
            out[o++] = (char)(0xE0 | (u >> 12));
            out[o++] = (char)(0x80 | ((u >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (u & 0x3F));
        }
    }
    out[o] = 0;
    if (!o) str_copy(out, cap, "Received");
}

static int received_dir(char *out, size_t cap) {
    char dir[PATH_CAP], name[96];
    if (!g_userdir[0]) return 0;
    settings_dir(dir, sizeof(dir));
    received_name(name, sizeof(name));
    join(out, cap, dir, name);
    return 1;
}

/* A setup another player sent (sub_526750 with Keep Received Setups): Settings/Received/<the sender's name><NN>.svm, NN
   the first free of 01 to 99 (99 written again when all are taken), the folders made. base is the sender's name made a
   file name (netsvm_file_base), text a setup file already read by netsvm_check. 1 written. */
int garage_received_save(const char *base, const char *text, char *path, size_t cap) {
    char dir[PATH_CAP], file[PATH_CAP];
    int i;
    if (path && cap) path[0] = 0;
    if (!text || !received_dir(dir, sizeof(dir))) return 0;
    {
        char settings[PATH_CAP];
        settings_dir(settings, sizeof(settings));
        MAKE_DIR(g_userdir);
        MAKE_DIR(settings);
        MAKE_DIR(dir);
    }
    for (i = 1; i < 100; i++) {
        snprintf(file, sizeof(file), "%s/%s%02d.svm", dir, base && base[0] ? base : "Unknown", i);
        if (!file_exists(file)) break;
    }
    if (i == 100) snprintf(file, sizeof(file), "%s/%s99.svm", dir, base && base[0] ? base : "Unknown");
    if (!write_text(file, text)) return 0;
    if (path && cap) str_copy(path, cap, file);
    /* The setups page shows it at its next reading (its folders and the picked folder's files). */
    folders_scan();
    files_scan();
    return 1;
}

/* Keep Received Setups' end of the folder (sub_529D70 at 1, the session left; sub_52C180 at 2, the program's start):
   its setup files removed (the port removes the .svm files only). The number removed. */
int garage_received_clear(void) {
    char dir[PATH_CAP], *names = 0;
    const char *p;
    int n, i, gone = 0;
    if (!received_dir(dir, sizeof(dir))) return 0;
    n = dir_list(dir, &names);
    for (i = 0, p = names; i < n && p; i++, p += strlen(p) + 1) {
        size_t l = strlen(p);
        char file[PATH_CAP];
        if (l < 5 || strcasecmp(p + l - 4, ".svm") != 0) continue;
        join(file, sizeof(file), dir, p);
#ifndef PHYS_HARNESS
        gone += plat_remove(file) == 0;
#else
        gone += remove(file) == 0;
#endif
    }
    free(names);
    if (gone) {
        folders_scan();
        files_scan();
    }
    return gone;
}

/* The FOLDERS list's row (the setups page's, the game's drawing of it): the current track's folder with "*" after its
   name, the received setups' folder with " [n]", its number of setup files; the others as they are. */
const char *garage_folder_text(int index) {
    static char out[128];
    char rec[96];
    if (index < 0 || index >= g_folder_n) return "";
    received_name(rec, sizeof(rec));
    trk_sync();
    if (g_trk.folder[0] && strcasecmp(g_folders[index], g_trk.folder) == 0) {
        snprintf(out, sizeof(out), "%s*", g_folders[index]);
    } else if (strcasecmp(g_folders[index], rec) == 0) {
        char dir[PATH_CAP], *names = 0;
        const char *p;
        int n, i, count = 0;
        received_dir(dir, sizeof(dir));
        n = dir_list(dir, &names);
        for (i = 0, p = names; i < n && p; i++, p += strlen(p) + 1) {
            size_t l = strlen(p);
            count += l >= 5 && strcasecmp(p + l - 4, ".svm") == 0;
        }
        free(names);
        snprintf(out, sizeof(out), "%s [%d]", g_folders[index], count);
    } else {
        return g_folders[index];
    }
    return out;
}

static void name_of(const char *path, char *out, size_t cap) {
    const char *s = strrchr(path, '/'), *b = strrchr(path, '\\');
    char *dot;
    if (b > s) s = b;
    str_copy(out, cap, s ? s + 1 : path);
    dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

/* A setup's text over the vehicle's files read again (spec 6.4): on success not modified, name the current one. The car
   takes it at once in the garage; out of it, at its next preparation (spec 7.1: a garage's change never acts on a car that
   drives). */
static int load_text(const char *text, const char *name) {
    static Garage t;
    read_units();
    build(&t, &g_veh);
    if (!svm_parse(&t, &g_veh, text)) return 0;
    t.modified = 0;
    g_gar = t;
    str_copy(g_cur_name, sizeof(g_cur_name), name);
    if (g_driving) g_dirty = 1;
    else changed_now();
    return 1;
}

/* Load (spec 6.4): the vehicle's files read again into the object, the file over it; on success not modified, and
   the file becomes Current. */
int garage_load_file(const char *path) {
    uint8_t *data = 0;
    size_t size = 0;
    char name[128];
    int ok;
    if (!g_ready || !read_file(path, &data, &size)) return 0;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    name_of(path, name, sizeof(name));
    ok = load_text((const char *)data, name);
    free(data);
    return ok;
}

void garage_net_fixed(int server_rule) {
    if ((server_rule != 0) != g_net_fixed_rule) g_dirty = 1;
    g_net_fixed_rule = server_rule != 0;
}

/* The server's fixed setup received (the game: class 5 subtype 39 kept, then sub_5BC880 for the player's car, which
   loads it with sub_5BAC30 over the HDV's setup and holds the garage to the FreeSettings). */
int garage_fixed_hold(const char *text) {
    free(g_fixed_text);
    g_fixed_text = text && text[0] ? xstrdup(text) : 0;
    g_dirty = 1;
    if (!g_fixed_text || !g_ready) return 0;
    return load_text(g_fixed_text, "");
}

/* ---------- FavoriteAndFixedSetups.gal: the favourite setups (spec 6.7) ---------- */

/* An AutoLoadEntry (sub_5BA570, read by sub_5B8D40, written by sub_5B8F10): the track's key (SettingsFolder as the GDB
   writes it), the vehicle classes ("" fits every vehicle), the session type it was made in (5 qualifying, 7 race;
   "not currently used" says the file, the search prefers it) and the setup file as the game names it, relative to the
   game folder ("UserData\<player>\Settings\<folder>\<name>.svm"). */
typedef struct GalEntry {
    char track[96];
    char classes[160];
    int session;
    char file[PATH_CAP];
} GalEntry;

static GalEntry *g_gal;
static int g_gal_n, g_gal_cap, g_gal_read;
static char g_player[64], g_header[160];
static int g_session_kind;
/* The favourite of the last arrival or Assign (the .gal object's +0x10, unk_B23C10), shown by "Default:". */
static char g_fav[PATH_CAP];

static void gal_path(char *out, size_t cap) {
    join(out, cap, g_userdir, "FavoriteAndFixedSetups.gal");
}

/* The session type of an entry (sub_5B9110): test day, practices 1 and 2, warmup and race 7; practices 3 and 4 and the
   qualifying 5. */
static int gal_type(void) {
    return g_session_kind < 3 || g_session_kind > 5 ? 7 : 5;
}

/* The player vehicle's classes as the .gal files them (the menus' answer; the VEH Classes without them). */
static const char *gal_classes(void) {
    return g_class_fn ? g_class_fn() : g_veh_class;
}

/* A setup of a Settings folder as the game names it in the .gal (sub_4CD0E0). */
static void gal_file(const char *folder, const char *name, char *out, size_t cap) {
    snprintf(out, cap, "UserData\\%s\\Settings\\%s\\%s", g_player, folder, name);
}

/* The port's path of a .gal file: relative to the game folder ("UserData\..." in the port's own UserData). */
static void gal_port_path(const char *file, char *out, size_t cap) {
    char *p;
    if (starts_ci(file, "UserData\\") || starts_ci(file, "UserData/")) snprintf(out, cap, "%s/%s", user_root(g_root), file);
    else snprintf(out, cap, "%s/%s", g_root, file);
    for (p = out; *p; p++) {
        if (*p == '\\') *p = '/';
    }
}

static GalEntry *gal_add(void) {
    if (g_gal_n == g_gal_cap) {
        g_gal_cap = g_gal_cap ? g_gal_cap * 2 : 8;
        g_gal = xrealloc(g_gal, (size_t)g_gal_cap * sizeof(*g_gal));
    }
    memset(&g_gal[g_gal_n], 0, sizeof(*g_gal));
    return &g_gal[g_gal_n++];
}

static void gal_write(void);

/* The port's former list (rfvita_garage.ini, "<folder>|<VEH Classes>=<name>", before the .gal was read) becomes .gal
   entries, then is removed. */
static void gal_migrate(void) {
    char path[PATH_CAP], line[512];
    uint8_t *data = 0;
    size_t size = 0;
    const char *p;
    GarageTrack list[512];
    int n, moved = 0;
    join(path, sizeof(path), g_userdir, "rfvita_garage.ini");
    if (!read_file(path, &data, &size)) return;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    n = g_tracks_fn ? g_tracks_fn(list, 512) : 0;
    for (p = (const char *)data; *p;) {
        char *bar, *eq, key[96] = "", folder[96];
        int i;
        GalEntry *e;
        p = next_text_line(p, line, sizeof(line));
        bar = strchr(line, '|');
        eq = bar ? strchr(bar, '=') : 0;
        if (!eq || !eq[1]) continue;
        *bar = 0;
        *eq = 0;
        for (i = 0; i < n && !key[0]; i++) {
            char k[96];
            if (list[i].folder && list[i].folder[0]) str_copy(k, sizeof(k), list[i].folder);
            else track_name(list[i].gdb, k, sizeof(k));
            folder_name(k, folder, sizeof(folder));
            if (strcasecmp(folder, line) == 0) str_copy(key, sizeof(key), k);
        }
        if (!key[0]) str_copy(key, sizeof(key), line);
        e = gal_add();
        str_copy(e->track, sizeof(e->track), key);
        str_copy(e->classes, sizeof(e->classes), strcasecmp(bar + 1, g_veh_class) == 0 ? gal_classes() : bar + 1);
        e->session = 7;
        {
            char name[PATH_CAP];
            snprintf(name, sizeof(name), "%s.svm", eq + 1);
            gal_file(line, name, e->file, sizeof(e->file));
        }
        moved++;
    }
    free(data);
    if (moved) gal_write();
#ifndef PHYS_HARNESS
    plat_remove(path);
#else
    remove(path);
#endif
}

/* Read once per player (sub_5BB8E0): each "AutoLoadEntry" line opens an entry, whose lines up to "}" give Track,
   Classes (one trailing space dropped), Session and File; other keys are passed over. */
static void gal_load(void) {
    char path[PATH_CAP], line[PATH_CAP + 64];
    uint8_t *data = 0;
    size_t size = 0;
    const char *p;
    GalEntry *e = 0;
    if (g_gal_read || !g_userdir[0]) return;
    g_gal_read = 1;
    g_gal_n = 0;
    gal_path(path, sizeof(path));
    if (read_file(path, &data, &size)) {
        data = xrealloc(data, size + 1);
        data[size] = 0;
        for (p = (const char *)data; *p;) {
            char *s, *eq;
            p = next_text_line(p, line, sizeof(line));
            cut_comment(line);
            s = trim(line);
            if (!e) {
                if (strcasecmp(s, "AutoLoadEntry") == 0) e = gal_add();
                continue;
            }
            if (strcmp(s, "}") == 0) {
                e = 0;
                continue;
            }
            eq = strchr(s, '=');
            if (!eq) continue;
            *eq = 0;
            {
                char *k = trim(s), *v = trim(eq + 1);
                if (strcasecmp(k, "Track") == 0) str_copy(e->track, sizeof(e->track), v);
                else if (strcasecmp(k, "Classes") == 0) {
                    size_t l;
                    str_copy(e->classes, sizeof(e->classes), v);
                    l = strlen(e->classes);
                    if (l > 0 && e->classes[l - 1] == ' ') e->classes[l - 1] = 0;
                } else if (strcasecmp(k, "Session") == 0) e->session = atoi(v);
                else if (strcasecmp(k, "File") == 0) str_copy(e->file, sizeof(e->file), v);
            }
        }
        free(data);
    }
    gal_migrate();
}

/* The file as the game writes it (sub_5BA960, sub_5B8F10): the engine's header line, then each entry. */
static void gal_write(void) {
    char path[PATH_CAP], *out;
    size_t n = 0, cap;
    int i;
    if (!g_userdir[0]) return;
    gal_load();
    cap = 256 + (size_t)g_gal_n * (PATH_CAP + 400);
    out = xmalloc(cap);
    out[0] = 0;
    if (g_header[0]) n += (size_t)snprintf(out + n, cap - n, "%s\r\n", g_header);
    for (i = 0; i < g_gal_n; i++) {
        const GalEntry *e = &g_gal[i];
        n += (size_t)snprintf(out + n, cap - n,
                              "AutoLoadEntry\r\n{\r\n  Track=\"%s\"\r\n  Classes=\"%s\"\r\n  Session=%d // not currently used\r\n"
                              "  File=\"%s\"\r\n}\r\n\r\n",
                              e->track, e->classes, e->session, e->file);
    }
    gal_path(path, sizeof(path));
    write_text(path, out);
    free(out);
}

void garage_gal_save(void) {
    gal_write();
}

/* Every entry of a file goes (sub_5BB590: a setup deleted, or missing when looked for); the favourite shown goes with
   it. Written with the next write. */
static void gal_forget(const char *file) {
    int i, o = 0;
    for (i = 0; i < g_gal_n; i++) {
        if (strcasecmp(g_gal[i].file, file) != 0) g_gal[o++] = g_gal[i];
    }
    g_gal_n = o;
    if (strcasecmp(g_fav, file) == 0) g_fav[0] = 0;
}

static int gal_fits(const GalEntry *e, const char *track, const char *cls) {
    return strcasecmp(e->track, track) == 0 && (!e->classes[0] || strcasecmp(e->classes, cls) == 0);
}

/* The favourite of the current track for the player's vehicle (sub_5BBAD0): the first entry of the track whose classes
   are empty or the vehicle's, unless a later one was made in the current session type and the first was not. A file
   that is gone takes its entries away: none then. */
static int gal_find(char *file, size_t cap) {
    const char *cls;
    int i, pick = -1, type = gal_type();
    char path[PATH_CAP];
    file[0] = 0;
    if (!g_userdir[0]) return 0;
    gal_load();
    trk_sync();
    cls = gal_classes();
    for (i = 0; i < g_gal_n; i++) {
        if (!gal_fits(&g_gal[i], g_trk.key, cls)) continue;
        if (pick < 0) pick = i;
        if (g_gal[i].session == type && g_gal[pick].session != type) pick = i;
    }
    if (pick < 0) return 0;
    gal_port_path(g_gal[pick].file, path, sizeof(path));
    if (!file_exists(path)) {
        char gone[PATH_CAP];
        str_copy(gone, sizeof(gone), g_gal[pick].file);
        gal_forget(gone);
        return 0;
    }
    str_copy(file, cap, g_gal[pick].file);
    return 1;
}

/* An AI car's fixed setup (sub_5BBAD0 for another car than the player's): the same pick among the .gal's entries of the
   track, with the AI car's vehicle class; out is the file's path. A file that is gone takes its entries away (none). */
int garage_fixed_setup(const char *veh_class, char *out, size_t cap) {
    int i, pick = -1, type = gal_type();
    const char *cls = veh_class ? veh_class : "";
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!g_userdir[0]) return 0;
    gal_load();
    trk_sync();
    for (i = 0; i < g_gal_n; i++) {
        if (!gal_fits(&g_gal[i], g_trk.key, cls)) continue;
        if (pick < 0) pick = i;
        if (g_gal[i].session == type && g_gal[pick].session != type) pick = i;
    }
    if (pick < 0) return 0;
    gal_port_path(g_gal[pick].file, out, cap);
    if (!file_exists(out)) {
        char gone[PATH_CAP];
        str_copy(gone, sizeof(gone), g_gal[pick].file);
        gal_forget(gone);
        out[0] = 0;
        return 0;
    }
    return 1;
}

/* A favourite set (sub_5BBCC0): the entry of the track and the player's classes takes the file (and the classes) when
   replace is set, else stays (1); without one, a new entry with the current session type. The file becomes the
   favourite shown and the .gal is written. Returns 0 when the file was set. */
static int gal_set(const char *file, const char *track, int replace) {
    const char *cls = gal_classes();
    int i;
    gal_load();
    for (i = 0; i < g_gal_n; i++) {
        if (gal_fits(&g_gal[i], track, cls)) break;
    }
    if (i < g_gal_n) {
        if (!replace) return 1;
        str_copy(g_gal[i].file, sizeof(g_gal[i].file), file);
        str_copy(g_gal[i].classes, sizeof(g_gal[i].classes), cls);
    } else {
        GalEntry *e = gal_add();
        str_copy(e->track, sizeof(e->track), track);
        str_copy(e->classes, sizeof(e->classes), cls);
        e->session = gal_type();
        str_copy(e->file, sizeof(e->file), file);
    }
    str_copy(g_fav, sizeof(g_fav), file);
    gal_write();
    return 0;
}

/* ---------- arrival, frame ---------- */

void garage_set_player(const char *root, const char *player, const char *header) {
    str_copy(g_root, sizeof(g_root), root ? root : "");
    if (root && player && player[0]) snprintf(g_userdir, sizeof(g_userdir), "%s/UserData/%s", user_root(root), player);
    else g_userdir[0] = 0;
    str_copy(g_player, sizeof(g_player), player ? player : "");
    str_copy(g_header, sizeof(g_header), header ? header : "");
    /* Another player: his .gal is read at its first use. */
    g_gal_read = 0;
    g_gal_n = 0;
    g_fav[0] = 0;
}

void garage_set_sources(const char *(*vehicle_classes)(void), int (*tracks)(GarageTrack *out, int cap)) {
    g_class_fn = vehicle_classes;
    g_tracks_fn = tracks;
}

const char *garage_take_log(void) {
    static char out[240];
    int i;
    out[0] = 0;
    if (g_log_n <= 0) return out;
    str_copy(out, sizeof(out), g_log[0]);
    for (i = 1; i < g_log_n; i++) str_copy(g_log[i - 1], sizeof(g_log[0]), g_log[i]);
    g_log_n--;
    return out;
}

void garage_set_vehicle(const char *veh_path, const char *veh_class, const char *const *types, const int *level_counts, int n) {
    int i;
    str_copy(g_veh_path, sizeof(g_veh_path), veh_path ? veh_path : "");
    str_copy(g_veh_class, sizeof(g_veh_class), veh_class ? veh_class : "");
    g_up_n = 0;
    for (i = 0; i < n && i < 32; i++) {
        str_copy(g_up_type[g_up_n], sizeof(g_up_type[0]), types[i] ? types[i] : "");
        g_up_levels[g_up_n++] = level_counts ? level_counts[i] : 1;
    }
}

static void read_context(int race_session) {
    double parc = settings_value("ParcFerme", 3), fr = settings_value("FreeSettings", -1);
    /* The fixed setup holds the garage only on the network (sub_5BC880: a server with Fixed Setups, or a client given the
       server's fixed setup); off line Fixed Setups gives the AI their setups (Fixed AI Setups) and holds nothing. */
    int fixed = g_net_fixed_rule || g_fixed_text != 0, p;
    /* ParcFerme 3 is the series' value (not read by the port: the GDB's, else off); 1 and 2 hold from the
       qualifying to the race, the port takes the race session. 2 ("same unless rain") is lifted for good once the
       track has been wet at a weather update of the qualifying or later (spec_meteo 7.2). */
    if (parc >= 3) parc = g_trk.have_parc ? g_trk.parc_ferme : 0;
    p = race_session && (dint(parc) == 1 || (dint(parc) == 2 && !weather_parc_lifted()));
    if (fr < 0) fr = g_trk.have_free ? g_trk.free_settings : 11;
    if (fixed != g_fixed || p != g_parc || dint(fr) != g_free_mask) g_dirty = 1;
    g_fixed = fixed;
    g_parc = p;
    g_free_mask = dint(fr);
}

void garage_arrive(void) {
    if (phys_setting_count() <= 0) {
        g_ready = 0;
        return;
    }
    read_units();
    build(&g_gar, &g_veh);
    g_gear_top = 0;
    g_drive = phys_ai_drive();
    read_laps();
    g_cur_name[0] = 0;
    g_ready = 1;
    g_dirty = 1;
    {
        int w;
        for (w = 0; w < 4; w++) {
            /* The garage's starting record: tyres at 86.7 C, 155 kPa (spec 5.8). */
            g_tyre_t[w][0] = g_tyre_t[w][1] = g_tyre_t[w][2] = 86.7;
            g_tyre_p[w] = 155.0;
        }
    }
    {
        /* The player's vehicle takes its favourite (sub_5BC880: the .gal's entry for the track and its classes, copied
           over tempGarage.svm and read), else the factory setup; "Default:" shows it. Then the Settings folders
           (sub_5BC730, after the vehicles). */
        char fav[PATH_CAP], path[PATH_CAP];
        int loaded = 0;
        trk_sync();
        if (gal_find(fav, sizeof(fav))) {
            gal_port_path(fav, path, sizeof(path));
            loaded = garage_load_file(path);
        }
        str_copy(g_fav, sizeof(g_fav), fav);
        if (g_userdir[0])
            garage_log("garage: favourite of track \"%s\", classes \"%s\", session type %d: \"%s\"%s", g_trk.key, gal_classes(),
                       gal_type(), fav, fav[0] && !loaded ? " (refused)" : "");
        if (g_fixed_text) {
            /* the server's fixed setup over it (sub_5BC880's received message) */
            loaded = load_text(g_fixed_text, "") || loaded;
            garage_log("garage: the server's fixed setup %s", loaded ? "loaded" : "refused");
        }
        if (g_userdir[0]) settings_folders();
        else g_folder_n = 0;
        g_folder_pick = folder_find(g_trk.folder);
        files_scan();
        if (loaded) return;
    }
    changed_now();
    g_gar.modified = 0;
}

void garage_frame(int session_active, int driving, int race_session, int session_kind) {
    static int was;
    g_session_kind = session_kind;
    g_driving = session_active && driving;
    if (session_active && !was) garage_arrive();
    was = session_active;
    if (!session_active || !g_ready) return;
    read_units();
    read_context(race_session);
    if (driving) {
        /* The recorded tyre temperatures and pressures, written by the player's car while it runs (spec 5.8): the
           three tread zones in their stored order. */
        PhysProbe pr;
        int w;
        phys_probe(&pr);
        for (w = 0; w < 4; w++) {
            g_tyre_t[w][0] = pr.tread_zone[w][0];
            g_tyre_t[w][1] = pr.tread_zone[w][1];
            g_tyre_t[w][2] = pr.tread_zone[w][2];
            g_tyre_p[w] = pr.pressure[w];
        }
    }
}

static void ensure(void) {
    if (!g_ready) garage_arrive();
    refresh();
}

/* ---------- gizmos ---------- */

static const char *suffix(const char *kind, const char *prefix) {
    size_t n = strlen(prefix);
    return strncmp(kind, prefix, n) == 0 ? kind + n : 0;
}

/* The gear window (the engine's extension, manual "More than seven forward gears (an extension of the engine)"): the
   page's seven gear spinners (GEARONE to GEARSEVEN) show gears g_gear_top + 1 to g_gear_top + 7; 0 with seven gears or
   fewer, where each spinner is its own gear as in the game (g_gear_top, kept with the object). */
static int gear_top(void) {
    int most = g_veh.forward - 7;
    if (most < 0) most = 0;
    if (g_gear_top > most) g_gear_top = most;
    if (g_gear_top < 0) g_gear_top = 0;
    return g_gear_top;
}

/* Spinner kind to the object's index, -1 when not a setting. */
static int resolve(const char *kind) {
    const char *s = suffix(kind, "APP_SPINBOX_GARAGE_");
    int i, c;
    if (!s) return -1;
    for (c = 0; c < 4; c++) {
        if (strncmp(s, k_corner_gizmo[c], 2) != 0) continue;
        for (i = 0; i < WHEEL_K; i++) {
            if (k_wheel_gizmo[i] && str_eq(s + 2, k_wheel_gizmo[i])) return WIDX(c, i);
        }
    }
    for (i = 0; i < GEN_N; i++) {
        if (str_eq(s, k_gen[i].gizmo)) return is_gear(i) ? gear_idx(gear_no(i) + gear_top()) : i;
    }
    return -1;
}

int garage_gear_row(const char *kind) {
    const char *s = suffix(kind, "APP_SPINBOX_GARAGE_");
    int i;
    if (!s) return 0;
    for (i = G_GEAR1; i < G_GEAR1 + 7; i++) {
        if (str_eq(s, k_gen[i].gizmo)) return i - G_GEAR1 + 1;
    }
    return 0;
}

/* These read the object as the page's spinners left it (they built it, ensure): an input or a picture never builds it. */
int garage_gear_shown(const char *kind) {
    int row = garage_gear_row(kind);
    return row && g_ready ? row + gear_top() : row;
}

int garage_gear_window(int *top, int *count) {
    if (top) *top = g_ready ? gear_top() : 0;
    if (count) *count = g_ready ? g_veh.forward : 0;
    return g_ready && g_veh.forward > 7;
}

int garage_gear_scroll(int delta) {
    int before;
    if (!g_ready || g_veh.forward <= 7) return 0;
    before = gear_top();
    g_gear_top = before + delta;
    return gear_top() != before;
}

static int item_is(const char *kind, const char *name) {
    const char *s = suffix(kind, "APP_SPINBOX_GARAGE_");
    return s && str_eq(s, name);
}

int garage_is_spinner(const char *kind) {
    return suffix(kind, "APP_SPINBOX_GARAGE_") != 0;
}

int garage_is_slider(const char *kind) {
    return suffix(kind, "APP_SLIDER_GARAGE_") != 0;
}

int garage_owns(const char *kind) {
    return garage_is_spinner(kind) || garage_is_slider(kind) || suffix(kind, "APP_TEXTVALUE_GARAGE") != 0 ||
           str_eq(kind, "APP_PICTURE_GEARRATIOS") || str_eq(kind, "APP_BUTTON_GARAGE_LOADFACTORYDEFAULTS") ||
           str_eq(kind, "APP_BUTTON_GARAGE_LOADSETUP") || str_eq(kind, "APP_BUTTON_GARAGE_SETSETUPASDEFAULT") ||
           str_eq(kind, "APP_TEXTVALUE_CURRENTVEHICLESETUP") || str_eq(kind, "APP_TEXTVALUE_FAVORITEGARAGESETUP");
}

int garage_visible(const char *kind) {
    /* Accept of the save dialog is hidden while the name is empty (sub_4C2E20, spec_menus_seance_options 4.2); Delete of
       the setups page without a setup picked in the list (spec 4.2, M). */
    if (str_eq(kind, "APP_BUTTON_GARAGE_SAVESETUP")) return save_name()[0] != 0;
    if (str_eq(kind, "APP_BUTTON_GARAGE_TODELETESETUP")) return g_file_pick >= 0 && g_file_pick < g_file_n;
    return 1;
}

void garage_spin_text(const char *kind, char *out, size_t cap) {
    int idx;
    if (str_eq(kind, "APP_SPINBOX_GARAGE_SYMMETRIC")) {
        ensure();
        /* The button's text is not made by the settings' formatter: Yes / No supposed (spec 12.8). */
        str_copy(out, cap, g_gar.symmetric ? "Yes" : "No");
        return;
    }
    idx = resolve(kind);
    ensure();
    if (idx < 0 || !g_ready) {
        str_copy(out, cap, "");
        return;
    }
    str_copy(out, cap, g_txt[idx]);
}

/* Test word "tyrelist" (port tool): the garage's text of the front compound for each step of its spinner, as the
   GENERAL page shows it (~Rain Tyre Name's word for the rain compound); 0 when the garage has no such setting. */
int garage_test_compounds(char *out, size_t cap) {
    static Garage t;
    size_t at = 0;
    int c;
    out[0] = 0;
    ensure();
    if (!g_ready || !g_gar.s[G_FCOMP].present) return 0;
    t = g_gar;
    for (c = 0; c < t.s[G_FCOMP].count && at < cap; c++) {
        char txt[64];
        t.s[G_FCOMP].cur = c;
        gtext(&t, &g_veh, G_FCOMP, txt, sizeof(txt));
        at += (size_t)snprintf(out + at, cap - at, "%s%d %s", c ? ", " : "", c, txt);
    }
    return 1;
}

int garage_spin_live(const char *kind) {
    int idx;
    ensure();
    if (!g_ready) return 0;
    if (str_eq(kind, "APP_SPINBOX_GARAGE_SYMMETRIC")) return 1;
    idx = resolve(kind);
    return idx >= 0 && g_live[idx];
}

void garage_spin_step(const char *kind, int dir) {
    int idx;
    ensure();
    if (!g_ready) return;
    if (str_eq(kind, "APP_SPINBOX_GARAGE_SYMMETRIC")) {
        /* The flag only: nothing is copied (spec 3.2). */
        g_gar.symmetric = !g_gar.symmetric;
        g_dirty = 1;
        return;
    }
    idx = resolve(kind);
    if (idx < 0 || !g_live[idx]) return;
    {
        int before = g_gar.s[idx].cur;
        change(&g_gar, &g_veh, idx, g_gar.s[idx].cur + dir);
        if (g_gar.s[idx].cur == before && (idx == G_FCOMP || idx == G_RCOMP)) {
            /* A compound skips the steps the rules refuse (the arrows try them all). */
            int c;
            for (c = before + dir; c >= 0 && c < g_gar.s[idx].count; c += dir) {
                change(&g_gar, &g_veh, idx, c);
                if (g_gar.s[idx].cur != before) break;
            }
        }
    }
    changed_now();
}

int garage_caption(const char *kind, char *out, size_t cap) {
    /* Each title through the dictionary (sub_4CD470). */
    int f;
    ensure();
    f = g_veh.flags;
    if (item_is(kind, "FRONTWING")) {
        switch (f & 0x18) {
        case 8: str_copy(out, cap, lang_tr("FRONT WING")); break;
        case 16: str_copy(out, cap, lang_tr("FRONT SPLITTER")); break;
        case 24: str_copy(out, cap, lang_tr("FRONT AIR DAM")); break;
        default: str_copy(out, cap, lang_tr("FRONT DOWNFORCE")); break;
        }
        return 1;
    }
    if (item_is(kind, "REARWING")) {
        switch (f & 0x60) {
        case 0x20: str_copy(out, cap, lang_tr("REAR WING")); break;
        case 0x40: str_copy(out, cap, lang_tr("REAR SPOILER")); break;
        default: str_copy(out, cap, lang_tr("REAR DOWNFORCE")); break;
        }
        return 1;
    }
    if (item_is(kind, "RADIATOR")) {
        str_copy(out, cap, lang_tr((f & 2) ? "RADIATOR SIZE" : "GRILLE TAPE"));
        return 1;
    }
    if (item_is(kind, "LEFTFENDERFLARE") || item_is(kind, "RIGHTFENDERFLARE")) {
        str_copy(out, cap, lang_tr((f & 128) ? "FLIP UPS" : "FENDER FLARE"));
        return 1;
    }
    return 0;
}

/* ---------- basic setup (spec 4) ---------- */

static int slider_index(const char *kind) {
    const char *s = suffix(kind, "APP_SLIDER_GARAGE_");
    if (!s) return -1;
    if (str_eq(s, "BASICDOWNFORCE")) return 0;
    if (str_eq(s, "BASICBALANCE")) return 1;
    if (str_eq(s, "BASICRIDE")) return 2;
    if (str_eq(s, "BASICGEARING")) return 3;
    return -1;
}

/* A slider's step: below 0.5 from step 0 to the factory one, above it from the factory one to the last. */
static void slide(GSet *s, double t) {
    int u = s->factory, n = s->count, c;
    if (t < 0.5) c = dint((double)u * 2.0 * t);
    else c = u + dint((double)(n - u - 1) * (2.0 * t - 1.0));
    s->cur = clampc(s, c);
}

/* The step whose value is nearest the target, the smaller one on a tie. */
static void nearest(GSet *s, double target) {
    double best = 1e300;
    int c, pick = s->cur;
    for (c = 0; c < s->count; c++) {
        double d = fabs(gval_at(s, c) - target);
        if (d < best) {
            best = d;
            pick = c;
        }
    }
    s->cur = pick;
}

/* Gearing (spec 4): targets from the factory overall ratios scaled by s, the middle gears halfway to an even spread
   in speed, the final drive that best keeps the first and last gears reachable, then each gear nearest its target
   plus 0.2 of the previous gear's miss, each strictly above the previous step. */
static void basic_gearing(Garage *g, double G) {
    GSet *fin = &g->s[G_FINAL];
    int idx[PHYS_GEARS_MAX], n = 0, k, f, c;
    double target[PHYS_GEARS_MAX], s, r1, rn;
    for (k = 0; k < PHYS_GEARS_MAX; k++) {
        GSet *gs = &g->s[gear_idx(k + 1)];
        gs->cur = gs->factory;
        if (gs->present) idx[n++] = gear_idx(k + 1);
    }
    fin->cur = fin->factory;
    if (n < 1) return;
    r1 = overall_ratio(g->s[idx[0]].factory, fin->factory);
    rn = overall_ratio(g->s[idx[n - 1]].factory, fin->factory);
    if (!(r1 > 0) || !(rn > 0)) return;
    if (G < 0.5) s = 2.0 * G + (1.0 - 2.0 * G) * overall_ratio(0, 0) / r1;
    else s = 1.0 - (2.0 * G - 1.0) + (2.0 * G - 1.0) * overall_ratio(g->s[idx[n - 1]].count - 1, fin->count - 1) / rn;
    for (k = 0; k < n; k++) target[k] = overall_ratio(g->s[idx[k]].factory, fin->factory) * s;
    for (k = 1; k < n - 1; k++) {
        double t = (double)k / (double)(n - 1);
        double even = 1.0 / (1.0 / target[0] + (1.0 / target[n - 1] - 1.0 / target[0]) * t);
        target[k] = 0.5 * (target[k] + even);
    }
    {
        double best = 1e300;
        int pick = fin->factory;
        for (f = 0; f < fin->count; f++) {
            double d1 = fmax(0.0, target[0] - overall_ratio(0, f));
            double d2 = fmax(0.0, overall_ratio(g->s[idx[n - 1]].count - 1, f) - target[n - 1]);
            double worst = fmax(d1, d2);
            if (worst < best || (worst == best && abs(f - fin->factory) < abs(pick - fin->factory))) {
                best = worst;
                pick = f;
            }
        }
        fin->cur = pick;
    }
    {
        double carry = 0;
        int prev = -1;
        for (k = 0; k < n; k++) {
            GSet *gs = &g->s[idx[k]];
            double want = target[k] + carry, best = 1e300, got;
            int pick = -1;
            for (c = prev + 1; c < gs->count; c++) {
                double d = fabs(overall_ratio(c, fin->cur) - want);
                if (d < best) {
                    best = d;
                    pick = c;
                }
            }
            if (pick < 0) pick = gs->count - 1;
            gs->cur = pick;
            got = overall_ratio(pick, fin->cur);
            carry = 0.2 * (got - target[k]);
            prev = pick;
        }
    }
}

/* Every setting of the basic page again from its factory step, whichever slider moved; the rules are not applied
   (spec 4, 12.9). */
static void basic_apply(Garage *g) {
    double D = g->basic[0], B = g->basic[1], R = g->basic[2];
    int w;
    slide(&g->s[G_FW], D + (B - 0.5) / 2.0);
    slide(&g->s[G_LFLARE], D + (B - 0.5) / 2.0);
    slide(&g->s[G_RFLARE], D + (B - 0.5) / 2.0);
    slide(&g->s[G_RW], D - (B - 0.5) / 2.0);
    slide(&g->s[G_FARB], (1.0 - B + R) / 2.0);
    slide(&g->s[G_RARB], (B + R) / 2.0);
    for (w = 0; w < 4; w++) {
        slide(&g->s[WIDX(w, W_SPRING)], R);
        slide(&g->s[WIDX(w, W_SBUMP)], R);
        slide(&g->s[WIDX(w, W_FBUMP)], R);
        slide(&g->s[WIDX(w, W_SREB)], R);
        slide(&g->s[WIDX(w, W_FREB)], R);
    }
    nearest(&g->s[G_BIAS], gval_at(&g->s[G_BIAS], g->s[G_BIAS].factory) + 0.14 * (B - 0.5));
    nearest(&g->s[G_SPLIT], gval_at(&g->s[G_SPLIT], g->s[G_SPLIT].factory) + 0.14 * (B - 0.5));
    basic_gearing(g, g->basic[3]);
}

float garage_slider_get(const char *kind) {
    int i = slider_index(kind);
    ensure();
    return i >= 0 ? (float)g_gar.basic[i] : 0.5f;
}

void garage_slider_set(const char *kind, float t) {
    int i = slider_index(kind);
    ensure();
    if (i < 0 || !g_ready || restricted()) return;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    g_gar.custom = 0;
    g_gar.modified = 1;
    g_gar.basic[i] = t;
    basic_apply(&g_gar);
    changed_now();
}

int garage_slider_live(void) {
    ensure();
    return g_ready && !restricted();
}

int garage_slider_text(const char *kind, char *out, size_t cap) {
    /* No number next to the sliders in the theme (spec 4). The Custom flag (the garage object's byte +7120): the class's
       caption 0, the "Custom" the page's display adds (sub_4E22C0, sub_5063A0), drawn through the dictionary ("Perso" in
       French: the real game's BASIC page of 27 November 2026, each row "Perso" and no thumb until one is dragged). */
    (void)kind;
    ensure();
    if (cap) out[0] = 0;
    if (!g_gar.custom) return 0;
    str_copy(out, cap, lang_tr("Custom"));
    return 1;
}

/* ---------- read-outs ---------- */

static void temps_text(int w, char *out, size_t cap) {
    double t[3];
    int z;
    for (z = 0; z < 3; z++) t[z] = g_units ? g_tyre_t[w][z] * 1.8 + 32.0 : g_tyre_t[w][z];
    if (g_horiz) {
        /* sub_5B6C80: the unit as written, "C." or "F." (not through the dictionary). */
        snprintf(out, cap, "%3d %3d %3d %s", dint(t[0]), dint(t[1]), dint(t[2]), g_units ? "F." : "C.");
    } else {
        /* A line per zone, zone 2 to 0 (sub_4D6770 adds them to the gizmo's list), the front right wheel's list first
           with the unit's line " C." / " F." (sub_5B3770). */
        snprintf(out, cap, "%s%s%3d\n%3d\n%3d", w == 1 ? (g_units ? " F." : " C.") : "", w == 1 ? "\n" : "", dint(t[2]), dint(t[1]), dint(t[0]));
    }
}

int garage_text(const char *kind, char *out, size_t cap) {
    const char *s;
    int c;
    if (str_eq(kind, "APP_TEXTVALUE_CURRENTVEHICLESETUP")) {
        ensure();
        /* "Current:" and the names in angle brackets through the dictionary (sub_4C9C80, sub_5BAB50). */
        if (g_fixed) snprintf(out, cap, "%s %s", lang_tr("Current:"), lang_tr("<Fixed Setup>"));
        else if (g_parc) snprintf(out, cap, "%s %s", lang_tr("Current:"), lang_tr("<Parc Ferme>"));
        else snprintf(out, cap, "%s %s%s", lang_tr("Current:"), g_cur_name[0] ? g_cur_name : lang_tr("<Factory Defaults>"), g_gar.modified ? "*" : "");
        return 1;
    }
    if (str_eq(kind, "APP_TEXTVALUE_FAVORITEGARAGESETUP")) {
        /* The favourite's name without its folder and extension (sub_4C91F0, sub_5BAA60), else <Factory Defaults>. */
        char name[160];
        ensure();
        name_of(g_fav, name, sizeof(name));
        snprintf(out, cap, "%s %s", lang_tr("Default:"), name[0] ? name : lang_tr("<Factory Defaults>"));
        return 1;
    }
    s = suffix(kind, "APP_TEXTVALUE_GARAGE");
    if (!s) return 0;
    ensure();
    /* The headings, ":" and the units through the dictionary (sub_5B85F0). */
    if (str_eq(s, "TOPSPEEDHEADER")) {
        snprintf(out, cap, "%s%s", lang_tr("EST. TOP SPEED"), lang_tr(":"));
        return 1;
    }
    if (str_eq(s, "CORNERINGHEADER")) {
        snprintf(out, cap, "%s%s", lang_tr("EST. CORNERING"), lang_tr(":"));
        return 1;
    }
    if (str_eq(s, "ACCELHEADER")) {
        snprintf(out, cap, "%s (0-%d %s)%s", lang_tr("EST. ACCEL."), g_speed ? 150 : 100, lang_tr(g_speed ? "kph" : "mph"), lang_tr(":"));
        return 1;
    }
    if (str_eq(s, "TOPSPEED") || str_eq(s, "CORNERING") || str_eq(s, "ACCELERATION")) {
        float top = 0, corner = 0, accel = 0;
        /* The values come from the port's estimate on the prepared car; the game's garage model (spec 5.5) is not
           ported (its coefficients and the cornering formula are uncertain, spec 12.10). */
        phys_estimate(&top, &corner, &accel);
        if (str_eq(s, "TOPSPEED")) snprintf(out, cap, "%d %s", dint(top * (g_speed ? 3.6 : 2.236936)), lang_tr(g_speed ? "kph" : "mph"));
        else if (str_eq(s, "CORNERING")) ffix_unit(out, cap, corner, 2, 0, "g");
        else ffix_unit(out, cap, accel, 2, 0, "s");
        return 1;
    }
    for (c = 0; c < 4; c++) {
        if (strncmp(s, k_corner_gizmo[c], 2) != 0) continue;
        if (str_eq(s + 2, "TIRETEMPS")) {
            temps_text(c, out, cap);
            return 1;
        }
        if (str_eq(s + 2, "TIREPRESSURE")) {
            if (g_units) ffix_unit(out, cap, g_tyre_p[c] * 0.1450377377, 1, 0, "psi");
            else snprintf(out, cap, "%d %s", dint(g_tyre_p[c]), lang_tr("kPa"));
            return 1;
        }
    }
    return 0;
}

void garage_factory_defaults(void) {
    int i;
    ensure();
    if (!g_ready || restricted()) return;
    /* Every step back to the factory, the sliders at 0.5, not modified; the symmetric flag stays (spec 6.6). */
    for (i = 0; i < SET_ALL; i++) g_gar.s[i].cur = g_gar.s[i].factory;
    for (i = 0; i < 4; i++) g_gar.basic[i] = 0.5;
    g_gar.modified = 0;
    g_cur_name[0] = 0;
    str_copy(g_message, sizeof(g_message), lang_tr("Factory Defaults Loaded"));
    changed_now();
}

const char *garage_take_message(void) {
    static char out[64];
    str_copy(out, sizeof(out), g_message);
    g_message[0] = 0;
    return out;
}

/* ---------- buttons, save name ---------- */

/* The chosen folder + name + ".svm" (sub_4CFF50); 0 without a folder or a name. */
static int save_path(const char *name, char *path, size_t cap) {
    char dir[PATH_CAP];
    if (!g_ready || g_folder_pick < 0 || g_folder_pick >= g_folder_n || !name[0]) return 0;
    settings_dir(dir, sizeof(dir));
    snprintf(path, cap, "%s/%s/%s.svm", dir, g_folders[g_folder_pick], name);
    return 1;
}

static void save_to(const char *name) {
    char path[PATH_CAP], *text;
    if (!save_path(name, path, sizeof(path))) return;
    text = svm_text(&g_gar, &g_veh);
    if (write_text(path, text)) {
        g_gar.modified = 0;
        str_copy(g_cur_name, sizeof(g_cur_name), name);
    }
    free(text);
    files_scan();
}

int garage_click(const char *kind) {
    if (str_eq(kind, "APP_BUTTON_GARAGE_LOADFACTORYDEFAULTS")) {
        garage_factory_defaults();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_GARAGE_LOADSETUP")) {
        char path[PATH_CAP];
        if (picked_path(path, sizeof(path))) garage_load_file(path);
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_GARAGE_SETSETUPASDEFAULT")) {
        /* Assign (sub_4D0180 → sub_4D0140): the picked setup becomes the favourite of the current track and the
           player's classes, replacing the one there. */
        char file[PATH_CAP];
        if (g_folder_pick >= 0 && g_folder_pick < g_folder_n && g_file_pick >= 0 && g_file_pick < g_file_n) {
            trk_sync();
            gal_file(g_folders[g_folder_pick], g_files[g_file_pick], file, sizeof(file));
            gal_set(file, g_trk.key, 1);
        }
        return 1;
    }
    return 0;
}

int garage_button(const char *kind) {
    if (str_eq(kind, "APP_BUTTON_GARAGE_SAVESETUP")) {
        /* Accept of the save dialog (sub_4CFF50): an existing file asks first, the dialog stays under the question
           (spec_menus_seance_options 4.3). */
        char path[PATH_CAP];
        if (save_path(save_name(), path, sizeof(path)) && file_exists(path)) {
#ifndef PHYS_HARNESS
            nav_open("GARAGE_SAVE_FILE_OVERWRITE_CONFIRMATION");
#endif
            return -1;
        }
        save_to(save_name());
    } else if (str_eq(kind, "APP_BUTTON_GARAGE_SAVESETUPCONFIRMATION")) {
        save_to(save_name());
    } else if (str_eq(kind, "APP_BUTTON_GARAGE_DELETESETUP")) {
        /* Accept of DELETE GARAGE SETUP: the picked .svm is removed and the list read again, nothing picked. */
        char path[PATH_CAP], file[PATH_CAP];
        if (picked_path(path, sizeof(path))) {
            /* Its .gal entries go with it (sub_4D00A0 → sub_5BB590). */
            gal_file(g_folders[g_folder_pick], g_files[g_file_pick], file, sizeof(file));
            remove(path);
            gal_load();
            gal_forget(file);
            g_file_pick = -1;
            files_scan();
        }
    }
    return 0;
}

/* The save dialog's name: the box proposes the current setup's name, else "Setup1"; a press on it opens the keyboard
   (textinput.c), left / right change its number. */
void garage_page_shown(const char *page_name) {
    if (!page_name) return;
    if (str_eq(page_name, "GARAGE_SAVE_FILE_TEXT_INPUT")) {
        set_save_name(g_cur_name[0] ? g_cur_name : "Setup1");
    } else if (str_eq(page_name, "BASIC GARAGE SETUPS")) {
        folders_scan();
        if (g_folder_pick < 0) g_folder_pick = folder_find(g_trk.folder);
        files_scan();
    }
}

void garage_name_step(int dir) {
    char name[128], base[128];
    size_t n;
    int num;
    str_copy(name, sizeof(name), save_name());
    n = strlen(name);
    while (n > 0 && name[n - 1] >= '0' && name[n - 1] <= '9') n--;
    num = atoi(name + n) + dir;
    if (num < 1) num = 1;
    str_copy(base, sizeof(base), name);
    base[n] = 0;
    snprintf(name, sizeof(name), "%s%d", base[0] ? base : "Setup", num);
    set_save_name(name);
}

/* ---------- gear chart (spec 5.7) ---------- */

/* The speed of gear k (0 = first) at its upshift point, m/s (sub_5B4F00): the driven tyre's radius from the TBC block of
   the compound set in the garage (the rear block of the rear compound x 0.98 x 0.98 on rear-wheel drive, the mean of
   the front block of the front compound and that rear block x 0.98 on four-wheel drive, the front block x 0.98 on
   front-wheel drive) times the engine's speed at the auto upshift (UpshiftAlgorithm: its fraction, 0.975 without the
   key, of the rev limit set here; with a second value above 0, that speed in rpm plus the limit's steps above its
   first) over the overall ratio. 0 when the tyres are missing. */
static double gear_shift_speed(int k) {
    const GSet *rev = &g_gar.s[G_REV];
    double ratio = overall_ratio(g_gar.s[gear_idx(k + 1)].cur, g_gar.s[G_FINAL].cur), front, rear, radius, w;
    float alg_rpm;
    if (phys_compound_count() <= 0) return 0;
    front = phys_compound_radius(g_gar.s[G_FCOMP].cur, 1);
    rear = phys_compound_radius(g_gar.s[G_RCOMP].cur, 3);
    if (g_drive == 2) radius = 0.98 * front;
    else if (g_drive == 1) radius = 0.98 * ((rear + front) * 0.5);
    else radius = 0.98 * (rear * 0.98);
    if (!(radius > 0) || !(ratio > 0)) return 0;
    alg_rpm = phys_hdv("CONTROLS", "UpshiftAlgorithm", 1, 0);
    if (alg_rpm > 0) w = (double)alg_rpm * (GAR_PI / 30.0) + gval(rev) - rev->min;
    else w = (double)phys_hdv("CONTROLS", "UpshiftAlgorithm", 0, 0.975f) * gval(rev);
    return radius * (w / ratio);
}

/* The chart (sub_4DE920), drawn over the widget's frame in screen pixels: (ox, oy) and (tx, ty), the widget's first two
   Offset_Pairs in menu units ("static gears": 43, 102 and 91, 23), are the origin and the point of 100 units of speed at
   the upshift's revs; right is the frame's right edge. Speed across (km/h or mph by Speed Units), revs up; each gear a
   red line, one pixel thick, from the revs it takes over at (0 for first, on the line from the origin to its own top) up
   to (its speed, the top). The scale is 1, or 1/2 while the last gear passes 300 units; when it changes it slides by
   half the frame's time a frame (0.0001 to 0.1), with a grey line at three times 100 units while it slides. A gear
   past the right edge is cut there and ends the chart; the first gear never is. The game counts seven gears at most
   (sub_5B4ED0); the chart counts every gear of the engine's (manual, "More than seven forward gears (an extension of
   the engine)"), by the same rule. */
void garage_draw_gears(int ox, int oy, int tx, int ty, int right) {
    static float scale = 1.0f;
    static uint64_t last_us;
    const unsigned red = RGBA8(255, 0, 0, 255), grey = RGBA8(128, 128, 128, 255);
    double speed[PHYS_GEARS_MAX], unit, target;
    int x0, y0, x1, y1, xr, n, k, x, prev_x, drop_y, dummy;
    uint64_t now = thread_now_us();
    float dt = last_us ? (float)((double)(now - last_us) * 1e-6) : 0.0f;
    last_us = now;
    ensure();
    if (!g_ready) return;
    ui_menu_to_px(ox, oy, &x0, &y0);
    ui_menu_to_px(tx, ty, &x1, &y1);
    ui_menu_to_px(right, 0, &xr, &dummy);
    /* The gears present from the first, up to the first missing one (sub_5B4ED0). */
    for (n = 0; n < PHYS_GEARS_MAX && g_gar.s[gear_idx(n + 1)].present; n++) {}
    unit = (double)(g_speed ? 3.6f : 2.2369363f);
    for (k = 0; k < n; k++) speed[k] = gear_shift_speed(k) * unit;
    target = n > 0 && speed[n - 1] > 300.0 ? 0.5 : 1.0;
    if ((double)scale != target) {
        float step = dt * 0.5f;
        if (step < 0.0001f) step = 0.0001f;
        if (step > 0.1f) step = 0.1f;
        if ((double)scale >= target) scale = (double)(scale - step) < target ? (float)target : scale - step;
        else scale = (double)(scale + step) > target ? (float)target : scale + step;
        x = (int)((double)scale * (double)(x1 - x0) * 3.0 + (double)x0);
        ui_line_px(x, y0, x, y1, grey);
    }
    if (scale != 1.0f) {
        for (k = 0; k < n; k++) speed[k] *= scale;
    }
    if (n <= 0) return;
    x = (int)((double)(x1 - x0) * (speed[0] * 0.01) + (double)x0);
    ui_line_px(x0, y0, x, y1, red);
    for (k = 1; k < n; k++) {
        prev_x = x;
        x = (int)(speed[k] * 0.01 * (double)(x1 - x0) + (double)x0);
        /* The revs it takes over at: its own line from the origin, at the shift's speed. */
        drop_y = x == x0 ? y1 : y1 - (int)((double)(y1 - y0) / (double)(x - x0) * (double)(x - prev_x));
        ui_line_px(prev_x, y1, x == x0 ? x : prev_x, drop_y, red);
        if (x > xr) {
            int y = (int)((double)(xr - prev_x) / (double)(x - prev_x) * (double)(y1 - drop_y) + (double)drop_y);
            ui_line_px(prev_x, drop_y, xr, y, red);
            return;
        }
        ui_line_px(x == x0 ? x : prev_x, drop_y, x, y1, red);
    }
}

/* ---------- harness ---------- */

int garage_line(int index, char *label, size_t lcap, char *text, size_t tcap, int *live) {
    if (index < 0 || index >= SET_ALL) return 0;
    ensure();
    if (index >= G_GEAR8) {
        snprintf(label, lcap, "GEAR %d", gear_no(index));
    } else if (index < GEN_N) {
        str_copy(label, lcap, k_gen_label[index]);
    } else {
        int w = (index - GEN_N) / WHEEL_K, k = (index - GEN_N) % WHEEL_K;
        snprintf(label, lcap, "%s %s", k_corner_gizmo[w], k_wheel_label[k]);
    }
    str_copy(text, tcap, g_ready ? g_txt[index] : "");
    if (live) *live = g_ready && g_live[index];
    return 1;
}

int garage_line_set(int index, int *cur, int *count, int *factory, int *present) {
    if (index < 0 || index >= SET_ALL) return 0;
    ensure();
    *cur = g_gar.s[index].cur;
    *count = g_gar.s[index].count;
    *factory = g_gar.s[index].factory;
    *present = g_ready && g_gar.s[index].present;
    return 1;
}

char *garage_svm_text(void) {
    ensure();
    return svm_text(&g_gar, &g_veh);
}

char *garage_setup_text(void) {
    ensure();
    return g_ready ? svm_text(&g_gar, &g_veh) : 0;
}

/* The settings the session lets the player change (the game's dword_B237B8, set when a session starts, sub_5BC880): all of
   them, or with a fixed setup or a parc ferme holding, the FreeSettings mask (spec_garage_moniteur 3.8): bit 0x20 lets
   the brake bias change on board, 0x80 the boost (spec_commandes 6.1, 6.2). */
int garage_adjust_mask(void) {
    return g_fixed || g_parc ? g_free_mask : 0x7FFFFFFF;
}
