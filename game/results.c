/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "results.h"

#include "career.h"

#include "common.h"
#include "fsutil.h"
#include "gamerand.h"
#include "net.h"
#include "plat.h"
#include "rfm.h"

#include <stdarg.h>
#include <strings.h>

/* Behaviour notes: spec_menus_seance_options 3 (format of the player's own files, 10.1 and 10.2). */


typedef struct Buf {
    char *p;
    size_t n, cap;
} Buf;

static void buf_add(Buf *b, const char *fmt, ...) {
    va_list ap;
    int need;
    if (b->cap - b->n < 256) {
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->p = xrealloc(b->p, b->cap);
    }
    for (;;) {
        va_start(ap, fmt);
        need = vsnprintf(b->p + b->n, b->cap - b->n, fmt, ap);
        va_end(ap);
        if (need < 0) return;
        if ((size_t)need < b->cap - b->n) break;
        while (b->cap - b->n <= (size_t)need) b->cap *= 2;
        b->p = xrealloc(b->p, b->cap);
    }
    b->n += (size_t)need;
}

static void buf_free(Buf *b) {
    free(b->p);
    memset(b, 0, sizeof(*b));
}

/* The game's text for its XML (sub_4846D0, spec_petits_systemes 7.4): a text without &, <, >, ", ' and without a byte
   from 0x80 up is written as it is; otherwise & < > " ' become &amp; &lt; &gt; &quot; &apos;, and each byte from
   0x80 up (the files' Latin-1) becomes its two UTF-8 bytes, into one buffer of the game whose writing stops once its
   place passes 504. Applied where the game applies it: names, mod, season, track, the stream's texts. */
static void buf_text(Buf *b, const char *s) {
    char out[520];
    size_t i, n = s ? strlen(s) : 0, k = 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x80 || c == '&' || c == '<' || c == '>' || c == '"' || c == '\'') break;
    }
    if (i == n) {
        if (n) buf_add(b, "%s", s);
        return;
    }
    for (i = 0; i < n && k <= 504; i++, k++) {
        unsigned char c = (unsigned char)s[i];
        const char *e = c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : c == '\'' ? "&apos;" : 0;
        if (e) {
            size_t m = strlen(e);
            memcpy(out + k, e, m);
            k += m - 1;
        } else if (c >= 0x80) {
            out[k++] = (char)(0xC0 | (c >> 6));
            out[k] = (char)(0x80 | (c & 0x3F));
        } else {
            out[k] = (char)c;
        }
    }
    out[k] = 0;
    buf_add(b, "%s", out);
}

static void buf_tag(Buf *b, const char *tag, const char *text) {
    buf_add(b, "<%s>", tag);
    buf_text(b, text);
    buf_add(b, "</%s>\n", tag);
}

/* A field the game writes as it is (Setting, VehFile, CarNumber, VehiclesAllowed, the finish and the aids' words). */
static void buf_raw_tag(Buf *b, const char *tag, const char *text) {
    buf_add(b, "<%s>%s</%s>\n", tag, text ? text : "", tag);
}

typedef struct ResCar {
    int used, slot, player, gone;
    char name[48];
    char veh_file[64], veh_name[96], car_type[64], car_class[64], number[16], team[96];
    ResultsLap *laps;
    int nlaps, lcap;
    float last_et, last_fuel; /* the line crossing that began the lap in progress (-1 none) */
    float split[2];           /* sector lines of the lap in progress, from its start (0 none) */
    int pitstops, pit_lap;
    int driver_changes; /* <NumDriverChanges>, written when not 0 (sub_48C600) */
    unsigned char code[8];    /* <UpgradeCode>: the vehicle's upgrade code (sub_47FB50) */
    float ballast;            /* <PenaltyMass>: the multiplayer's /setmass, written when above 0 (the vehicle's +15812) */
    char drivers[4][64];      /* the vehicle's drivers (results_drivers), the first one first */
    int ndrivers, driver_cur; /* how many, and the one at the wheel */
} ResCar;

static struct {
    int on;
    char root[PATH_CAP], setting[32], player[64], mod[64], season[64], venue[96], course[96], event[96], allowed[160];
    long long date;
    char date_str[32];
    ResultsWeekend w;
    Buf blocks; /* sessions closed so far (Multi-session Results 1) */
    int closed;
    char suffix_last[4];
} g_wk;
/* The network's header fields (results_network): the server's name and its message of the day, "" off line. */
static char g_net_server[64], g_net_motd[128];

static struct {
    int on, kind, laps;
    float minutes;
    long long date;
    char date_str[32];
    Buf stream;
} g_ses;

/* The cars of the weekend's results (results_car): every car a session listed, the player, the field and those booted
   since, in g_cars_room entries grown as they come (no bound but the session's). */
static ResCar *g_cars;
static int g_cars_room;
static char g_last_file[PATH_CAP];

static const char *const k_block[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};
static const char *const k_suffix[8] = {"ST", "S1", "S2", "S3", "S4", "SQ", "SW", "SR"};

/* The clock of the moment: seconds since 1970 (UTC) and the local date as the game writes it. */
static long long now_unix(void) {
    return plat_unix_time();
}

static void now_local(PlatDate *dt) {
    memset(dt, 0, sizeof(*dt));
    plat_local_date(dt);
}

static void date_text(char *out, size_t cap) {
    PlatDate dt;
    now_local(&dt);
    snprintf(out, cap, "%04d/%02d/%02d %02d:%02d:%02d", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
}

static void cars_clear(void) {
    int i;
    for (i = 0; i < g_cars_room; i++) free(g_cars[i].laps);
    if (g_cars_room > 0) memset(g_cars, 0, sizeof(ResCar) * (size_t)g_cars_room);
}

static ResCar *car_of(int slot) {
    int i;
    for (i = 0; i < g_cars_room; i++) {
        if (g_cars[i].used && g_cars[i].slot == slot) return &g_cars[i];
    }
    return 0;
}

void results_weekend_open(const ResultsWeekend *w) {
    buf_free(&g_wk.blocks);
    memset(&g_wk, 0, sizeof(g_wk));
    cars_clear();
    buf_free(&g_ses.stream);
    memset(&g_ses, 0, sizeof(g_ses));
    if (!w) return;
    g_wk.w = *w;
    str_copy(g_wk.root, sizeof(g_wk.root), w->root ? w->root : "");
    str_copy(g_wk.setting, sizeof(g_wk.setting), w->setting ? w->setting : "");
    str_copy(g_wk.player, sizeof(g_wk.player), w->player_file ? w->player_file : "");
    str_copy(g_wk.mod, sizeof(g_wk.mod), w->mod ? w->mod : "");
    str_copy(g_wk.season, sizeof(g_wk.season), w->season ? w->season : "");
    str_copy(g_wk.venue, sizeof(g_wk.venue), w->venue ? w->venue : "");
    str_copy(g_wk.course, sizeof(g_wk.course), w->course ? w->course : "");
    str_copy(g_wk.event, sizeof(g_wk.event), w->event ? w->event : "");
    str_copy(g_wk.allowed, sizeof(g_wk.allowed), w->vehicles_allowed ? w->vehicles_allowed : "");
    g_wk.date = now_unix();
    date_text(g_wk.date_str, sizeof(g_wk.date_str));
    g_wk.on = 1;
}

void results_network(const char *server, const char *motd) {
    str_copy(g_net_server, sizeof(g_net_server), server ? server : "");
    str_copy(g_net_motd, sizeof(g_net_motd), motd ? motd : "");
}

void results_session_open(int kind, int laps, float minutes) {
    cars_clear();
    buf_free(&g_ses.stream);
    memset(&g_ses, 0, sizeof(g_ses));
    if (!g_wk.on) return;
    g_ses.kind = kind < 0 || kind > 7 ? 0 : kind;
    g_ses.laps = laps;
    g_ses.minutes = minutes;
    g_ses.date = now_unix();
    date_text(g_ses.date_str, sizeof(g_ses.date_str));
    g_ses.on = 1;
}

/* key=value of a VEH (comments cut, quotes taken off). */
static void veh_key(const char *text, const char *key, char *out, size_t cap) {
    const char *p = text;
    size_t kl = strlen(key);
    out[0] = 0;
    while (p && *p) {
        const char *line = p, *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        p = end ? end + 1 : 0;
        while (len && (*line == ' ' || *line == '\t')) {
            line++;
            len--;
        }
        if (len > kl && strncasecmp(line, key, kl) == 0) {
            const char *q = line + kl;
            while (q < line + len && (*q == ' ' || *q == '\t')) q++;
            if (q < line + len && *q == '=') {
                char val[192];
                size_t n = (size_t)(line + len - q - 1), k;
                char *c;
                if (n >= sizeof(val)) n = sizeof(val) - 1;
                memcpy(val, q + 1, n);
                val[n] = 0;
                c = strstr(val, "//");
                if (c) *c = 0;
                str_trim(val);
                k = strlen(val);
                if (k >= 2 && val[0] == '"' && val[k - 1] == '"') {
                    val[k - 1] = 0;
                    str_copy(out, cap, val + 1);
                } else {
                    str_copy(out, cap, val);
                }
                return;
            }
        }
    }
}

void results_car(int slot, const char *name, const char *veh_path, int player) {
    ResCar *c = car_of(slot);
    int i;
    /* A car already listed keeps its laps (the race puts the field on its grid again). */
    if (!g_ses.on || c) return;
    for (i = 0; i < g_cars_room && g_cars[i].used; i++) {
    }
    if (i >= g_cars_room) {
        int room = g_cars_room ? 2 * g_cars_room : 16;
        g_cars = xrealloc(g_cars, sizeof(ResCar) * (size_t)room);
        memset(g_cars + g_cars_room, 0, sizeof(ResCar) * (size_t)(room - g_cars_room));
        g_cars_room = room;
    }
    c = &g_cars[i];
    memset(c, 0, sizeof(*c));
    c->used = 1;
    c->slot = slot;
    c->player = player;
    c->last_et = -1.0f;
    str_copy(c->name, sizeof(c->name), name && name[0] ? name : "AI");
    if (veh_path && veh_path[0]) {
        const char *base = strrchr(veh_path, '/');
        const char *b2 = strrchr(veh_path, '\\');
        uint8_t *text = 0;
        size_t size = 0;
        char *u;
        if (b2 && (!base || b2 > base)) base = b2;
        str_copy(c->veh_file, sizeof(c->veh_file), base ? base + 1 : veh_path);
        for (u = c->veh_file; *u; u++) *u = (char)toupper((unsigned char)*u);
        if (read_file(veh_path, &text, &size) && text) {
            char cat[160], upg[128], *last;
            text = xrealloc(text, size + 1);
            text[size] = 0;
            veh_key((char *)text, "Description", c->veh_name, sizeof(c->veh_name));
            /* An AI car's driver is the VEH's (the player is the profile). */
            if (!player) {
                char drv[48];
                veh_key((char *)text, "Driver", drv, sizeof(drv));
                if (drv[0]) str_copy(c->name, sizeof(c->name), drv);
            }
            veh_key((char *)text, "Number", c->number, sizeof(c->number));
            veh_key((char *)text, "Team", c->team, sizeof(c->team));
            veh_key((char *)text, "Category", cat, sizeof(cat));
            veh_key((char *)text, "Upgrades", upg, sizeof(upg));
            free(text);
            /* CarType: the last level of the VEH's Category ("NationalStockCar,Season 2006,Centennial"). */
            last = strrchr(cat, ',');
            str_copy(c->car_type, sizeof(c->car_type), last ? last + 1 : cat);
            str_trim(c->car_type);
            /* CarClass: the upgrade file's DisplayClassOverride (its comment: "the Class in the monitor and results
               file"), else the CarType (M: a class of the upgrade packages is not modelled). */
            str_copy(c->car_class, sizeof(c->car_class), c->car_type);
            if (upg[0]) {
                char dir[PATH_CAP], path[PATH_CAP];
                parent_of(veh_path, dir, sizeof(dir));
                if (walk_find(dir, upg, path, sizeof(path)) && read_file(path, &text, &size) && text) {
                    char over[64];
                    text = xrealloc(text, size + 1);
                    text[size] = 0;
                    veh_key((char *)text, "DisplayClassOverride", over, sizeof(over));
                    if (over[0]) str_copy(c->car_class, sizeof(c->car_class), over);
                    free(text);
                }
            }
        }
    }
}

void results_car_code(int slot, const unsigned char *code) {
    ResCar *c = car_of(slot);
    if (c && code) memcpy(c->code, code, sizeof(c->code));
}

void results_car_ballast(int slot, float kg) {
    ResCar *c = car_of(slot);
    if (c) c->ballast = kg;
}

void results_car_take(int to, int from) {
    ResCar *t = car_of(to), *f = car_of(from);
    int k;
    if (!t || !f || t == f) return;
    free(t->laps);
    t->laps = f->laps;
    t->nlaps = f->nlaps;
    t->lcap = f->lcap;
    f->laps = 0;
    f->nlaps = f->lcap = 0;
    t->last_et = f->last_et;
    t->last_fuel = f->last_fuel;
    t->split[0] = f->split[0];
    t->split[1] = f->split[1];
    t->pitstops = f->pitstops;
    t->pit_lap = f->pit_lap;
    t->driver_changes = f->driver_changes;
    for (k = 0; k < 4; k++) str_copy(t->drivers[k], sizeof(t->drivers[k]), f->drivers[k]);
    t->ndrivers = f->ndrivers;
    t->driver_cur = f->driver_cur;
    f->last_et = -1.0f;
    f->split[0] = f->split[1] = 0;
    f->pitstops = 0;
    f->used = 0;
}

void results_car_gone(int slot) {
    ResCar *c = car_of(slot);
    if (c) c->gone = 1;
}

static void (*g_cross_hook)(int slot, int point, double et, float into, int lap);

void results_on_cross(void (*fn)(int slot, int point, double et, float into, int lap)) {
    g_cross_hook = fn;
}

void results_lap_pad(int slot, int laps) {
    ResCar *c = car_of(slot);
    if (!g_ses.on || !c || laps > 9999) return;
    while (c->nlaps < laps) {
        ResultsLap *l;
        if (c->nlaps >= c->lcap) {
            c->lcap = c->lcap ? c->lcap * 2 : 16;
            c->laps = xrealloc(c->laps, sizeof(ResultsLap) * (size_t)c->lcap);
        }
        l = &c->laps[c->nlaps++];
        memset(l, 0, sizeof(*l));
        l->et = -1.0f;
        l->time = -1.0f;
        l->place = 1;
        l->driver = (signed char)c->driver_cur;
    }
}

void results_cross(int slot, int point, double et_s, double cross_s, float time, float fuel, int place) {
    ResCar *c = car_of(slot);
    /* The crossing's time as the scoring keeps it, its float (sub_46C6F0: the step instant less the part of the tick
       before the line, sub_595580); the stream's line the clock's double itself (sub_486760). Until 27 November 2026
       both the float of the clock, then the crossing the clock of its tick. */
    float et = (float)cross_s;
    if (!g_ses.on || !c) return;
    /* The replay's timing event of this line (spec_replay 10.3): the time into the lap (the lap's time at the line, -1
       none), the laps done. */
    if (g_cross_hook)
        g_cross_hook(slot, point, cross_s, point ? (c->last_et >= 0 ? et - c->last_et : -1.0f) : (time > 0 ? time : -1.0f), c->nlaps);
    if (point == 1 || point == 2) {
        if (c->last_et >= 0) c->split[point - 1] = et - c->last_et;
        buf_add(&g_ses.stream, "<Score et=\"%.1f\">", et_s);
        buf_text(&g_ses.stream, c->name);
        buf_add(&g_ses.stream, "(%d) lap=%d point=%d t=-1.000 et=%.3f</Score>\n", slot, c->nlaps, point, et);
        return;
    }
    if (c->nlaps >= c->lcap) {
        c->lcap = c->lcap ? c->lcap * 2 : 16;
        c->laps = xrealloc(c->laps, sizeof(ResultsLap) * (size_t)c->lcap);
    }
    {
        ResultsLap *l = &c->laps[c->nlaps++];
        memset(l, 0, sizeof(*l));
        l->et = c->last_et;
        l->time = time > 0 ? time : -1.0f;
        l->fuel = c->last_et >= 0 ? c->last_fuel : (fuel > 0 ? fuel : 0.0f);
        l->place = (short)(place > 0 ? place : 1);
        l->pit = (char)c->pit_lap;
        l->driver = (signed char)c->driver_cur;
        if (l->time > 0 && c->split[0] > 0 && c->split[1] > c->split[0] && c->split[1] < l->time) {
            l->s1 = c->split[0];
            l->s2 = c->split[1];
        }
    }
    c->last_et = et;
    if (fuel >= 0) c->last_fuel = fuel;
    c->split[0] = c->split[1] = 0;
    c->pit_lap = 0;
    buf_add(&g_ses.stream, "<Score et=\"%.1f\">", et_s);
    buf_text(&g_ses.stream, c->name);
    buf_add(&g_ses.stream, "(%d) lap=%d point=0 t=%.3f et=%.3f</Score>\n", slot, c->nlaps, time > 0 ? time : -1.0f, et);
}

void results_lap_control(int slot, unsigned word) {
    ResCar *c = car_of(slot);
    if (!g_ses.on || !c || c->nlaps <= 0) return;
    c->laps[c->nlaps - 1].ctl = word | RESULTS_CTL_SET;
}

void results_lap_control_fill(int slot, unsigned word) {
    ResCar *c = car_of(slot);
    int k;
    if (!g_ses.on || !c) return;
    for (k = 0; k < c->nlaps; k++) {
        if (!(c->laps[k].ctl & RESULTS_CTL_SET)) c->laps[k].ctl = word | RESULTS_CTL_SET;
    }
}

/* The text of a word (sub_48C600): who drove, then each aid in use with its level. */
static void ctl_text(unsigned w, char *out, size_t cap) {
    static const struct {
        const char *name;
        int shift, bits;
    } k[] = {{"TC", 2, 3},     {"ABS", 4, 3},   {"Stability", 6, 3}, {"AutoShift", 8, 3}, {"Steering", 10, 3},  {"Braking", 12, 3},
             {"Clutch", 14, 0}, {"Invulnerable", 15, 0}, {"Opposite", 16, 0}, {"SpinRecovery", 17, 0}, {"AutoPit", 18, 0},
             {"AutoLift", 19, 0}, {"AutoBlip", 20, 0}};
    size_t i, n;
    str_copy(out, cap, (w & 3u) == 3u ? "MixedControl" : (w & 1u) ? "AIControl" : (w & 2u) ? "PlayerControl" : "UnknownControl");
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        unsigned v = (w >> k[i].shift) & (unsigned)(k[i].bits ? k[i].bits : 1);
        if (!v) continue;
        n = strlen(out);
        if (n + 2 >= cap) break;
        if (k[i].bits) snprintf(out + n, cap - n, ",%s=%u", k[i].name, v);
        else snprintf(out + n, cap - n, ",%s", k[i].name);
    }
}

void results_stream(const char *kind, double et, const char *text) {
    if (!g_ses.on || !kind || !text) return;
    buf_add(&g_ses.stream, "<%s et=\"%.1f\">", kind, et);
    buf_text(&g_ses.stream, text);
    buf_add(&g_ses.stream, "</%s>\n", kind);
}

void results_pit(int slot) {
    ResCar *c = car_of(slot);
    if (!g_ses.on || !c) return;
    c->pitstops++;
    c->pit_lap = 1;
}

void results_drivers(int slot, const char (*names)[64], int n, int cur) {
    ResCar *c = car_of(slot);
    int k;
    if (!c || !names) return;
    if (n > 4) n = 4;
    for (k = 0; k < 4; k++) str_copy(c->drivers[k], sizeof(c->drivers[k]), k < n ? names[k] : "");
    c->ndrivers = n;
    c->driver_cur = cur >= 0 && cur < n ? cur : 0;
}

int results_drivers_same(int slot, const char (*names)[64], int n) {
    const ResCar *c = car_of(slot);
    int k;
    if (!c || !names) return 1;
    if (n > 4) n = 4;
    if (c->ndrivers != n || c->driver_cur != 0) return 0;
    for (k = 0; k < n; k++) {
        if (strcmp(c->drivers[k], names[k]) != 0) return 0;
    }
    return 1;
}

void results_driver_changes(int slot, int n) {
    ResCar *c = car_of(slot);
    if (!g_ses.on || !c) return;
    c->driver_changes = n;
}

const char *results_car_number(int slot) {
    ResCar *c = car_of(slot);
    return c ? c->number : "";
}

int results_laps(int slot, const ResultsLap **laps) {
    ResCar *c = car_of(slot);
    *laps = c ? c->laps : 0;
    return c ? c->nlaps : 0;
}

/* <LogDir>Results/ under the port's own folder for the game folder (plat_own_root: the game folder itself on the
   Vita, run/ on the PC but in an Open-rFactor copy, as every UserData path), made when missing. */
static void results_dir(char *out, size_t cap) {
    char rel[160], found[PATH_CAP], *c;
    const char *base = plat_own_root(g_wk.root);
    size_t n;
    rfm_config_value(g_wk.root, "LogDir", "UserData\\Log\\", rel, sizeof(rel));
    for (c = rel; *c; c++) {
        if (*c == '\\') *c = '/';
    }
    while (rel[0] == '/') memmove(rel, rel + 1, strlen(rel));
    n = strlen(rel);
    if (n && rel[n - 1] == '/') rel[n - 1] = 0;
    if (rel[0] && resolve_from(base, rel, found, sizeof(found))) snprintf(out, cap, "%s", found);
    else snprintf(out, cap, "%s/%s", base, rel);
    n = strlen(out);
    if (n + 9 < cap) {
        char res[PATH_CAP];
        if (find_ci(out, "Results", res, sizeof(res))) snprintf(out, cap, "%s", res);
        else snprintf(out + n, cap - n, "/Results");
    }
    make_dirs(out);
}

typedef struct OldFile {
    int key[6];
    char name[96];
} OldFile;

static int old_cmp(const void *a, const void *b) {
    const OldFile *x = a, *y = b;
    int k;
    for (k = 0; k < 6; k++) {
        if (x->key[k] != y->key[k]) return x->key[k] - y->key[k];
    }
    return strcasecmp(x->name, y->name);
}

/* Number Race Results: with more than that many XML files in the folder, the files named by the game's convention with
   the same session suffix go oldest first until that number less one of them are left (before the new one). */
static void rotate(const char *dir, const char *suffix) {
    char *names = 0, *p;
    int n = dir_list(dir, &names), i, xml = 0, m = 0, keep = g_wk.w.keep;
    OldFile *list;
    if (n <= 0 || keep <= 0) {
        free(names);
        return;
    }
    list = xmalloc(sizeof(OldFile) * (size_t)n);
    for (p = names, i = 0; i < n; i++, p += strlen(p) + 1) {
        size_t len = strlen(p);
        int k[7], used = 0;
        if (len < 4 || strcasecmp(p + len - 4, ".xml") != 0) continue;
        xml++;
        if (sscanf(p, "%d_%d_%d_%d_%d_%d-%d%n", &k[0], &k[1], &k[2], &k[3], &k[4], &k[5], &k[6], &used) == 7 && used > 0) {
            const char *rest = p + used;
            size_t sl = strlen(suffix);
            if (strlen(rest) == sl + 4 && strncasecmp(rest, suffix, sl) == 0 && len < sizeof(list[0].name)) {
                memcpy(list[m].key, k, sizeof(list[m].key));
                str_copy(list[m].name, sizeof(list[m].name), p);
                m++;
            }
        }
    }
    if (xml > keep) {
        qsort(list, (size_t)m, sizeof(OldFile), old_cmp);
        for (i = 0; i < m && m - i > keep - 1; i++) {
            char path[PATH_CAP];
            snprintf(path, sizeof(path), "%s/%s", dir, list[i].name);
            plat_remove(path);
        }
    }
    free(list);
    free(names);
}

static void header(Buf *b) {
    static const char *const conn[7] = {"28k", "56k", "ISDN", "128kbps cable/dsl", "256kbps cable/dsl", "LAN", "custom"};
    const ResultsWeekend *w = &g_wk.w;
    buf_add(b, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE rF [\n<!ENTITY rFEnt \"rFactor Entity\">\n]>\n<rFactorXML version=\"1.0\">\n<RaceResults>\n");
    buf_raw_tag(b, "Setting", g_wk.setting);
    if (g_net_server[0]) buf_tag(b, "ServerName", g_net_server);
    buf_tag(b, "PlayerFile", g_wk.player);
    buf_add(b, "<DateTime>%lld</DateTime>\n", g_wk.date);
    buf_raw_tag(b, "TimeString", g_wk.date_str);
    buf_tag(b, "Mod", g_wk.mod);
    buf_tag(b, "Season", g_wk.season);
    buf_tag(b, "TrackVenue", g_wk.venue);
    buf_tag(b, "TrackCourse", g_wk.course);
    buf_tag(b, "TrackEvent", g_wk.event);
    buf_add(b, "<TrackLength>%.1f</TrackLength>\n<GameVersion>1.255</GameVersion>\n<Dedicated>%d</Dedicated>\n", w->track_length, net_dedicated() ? 1 : 0);
    buf_add(b, "<ConnectionType upload=\"%d\" download=\"%d\">%s</ConnectionType>\n", w->conn_up, w->conn_down,
            conn[w->conn_type >= 0 && w->conn_type < 7 ? w->conn_type : 2]);
    if (g_net_server[0]) buf_tag(b, "MOTD", g_net_motd);
    buf_add(b, "<RaceLaps>%d</RaceLaps>\n<RaceTime>%d</RaceTime>\n<MechFailRate>%d</MechFailRate>\n<DamageMult>%d</DamageMult>\n", w->race_laps,
            (int)(w->race_time + 0.5f), w->mech_fail_rate, w->damage_mult);
    buf_add(b, "<FuelMult>%g</FuelMult>\n<TireMult>%g</TireMult>\n", w->fuel_mult, w->tire_mult);
    buf_raw_tag(b, "VehiclesAllowed", g_wk.allowed);
    buf_add(b, "<ParcFerme>%d</ParcFerme>\n<FixedSetups>%d</FixedSetups>\n<FreeSettings>%d</FreeSettings>\n<FixedUpgrades>%d</FixedUpgrades>\n",
            w->parc_ferme, w->fixed_setups, w->free_settings, w->fixed_upgrades);
}

static const char *finish_text(int status) {
    return status == 1 ? "Finished Normally" : status == 2 ? "DNF" : status == 3 ? "DQ" : "None";
}

static const char *dnf_text(int why) {
    static const char *const t[10] = {"DNF", "Engine", "Gearbox", "Clutch", "Suspension", "Brakes", "Accident", "Clutch", "Electronics", "Fuel"};
    return t[why > 0 && why < 10 ? why : 0];
}

static void time4(Buf *b, float t) {
    if (t > 0) buf_add(b, "%.4f", t);
    else buf_add(b, "--.----");
}

static void driver(Buf *b, const ResultsDriver *d, const ResCar *c, int race) {
    int k;
    buf_add(b, "<Driver>\n");
    /* The name of the driver at the wheel (sub_48C600: the vehicle's current name). */
    buf_tag(b, "Name", c->ndrivers > 0 ? c->drivers[c->driver_cur] : c->name);
    buf_add(b, "<Connected>%d</Connected>\n", c->gone ? 0 : 1);
    buf_raw_tag(b, "VehFile", c->veh_file);
    buf_add(b, "<UpgradeCode>%02x%02x%02x%02x %02x%02x%02x%02x</UpgradeCode>\n", c->code[0], c->code[1], c->code[2], c->code[3], c->code[4],
            c->code[5], c->code[6], c->code[7]);
    buf_tag(b, "VehName", c->veh_name);
    buf_tag(b, "CarType", c->car_type);
    buf_tag(b, "CarClass", c->car_class);
    buf_raw_tag(b, "CarNumber", c->number);
    buf_tag(b, "TeamName", c->team);
    buf_add(b, "<isPlayer>%d</isPlayer>\n", c->player ? 1 : 0);
    if (c->driver_changes > 0) buf_add(b, "<NumDriverChanges>%d</NumDriverChanges>\n", c->driver_changes);
    if (race) buf_add(b, "<GridPos>%d</GridPos>\n", d->grid);
    buf_add(b, "<Position>%d</Position>\n", d->position);
    if (race) buf_add(b, "<ClassGridPos>%d</ClassGridPos>\n", d->class_grid);
    {
        /* The points as the game writes its numbers (sub_5BD740: one decimal, ".0" taken off). */
        char pts[32], cpts[32];
        career_number(d->points, 0, pts, sizeof(pts));
        career_number(d->class_points, 0, cpts, sizeof(cpts));
        buf_add(b, "<ClassPosition>%d</ClassPosition>\n<Points>%s</Points>\n<ClassPoints>%s</ClassPoints>\n", d->class_position, pts, cpts);
    }
    buf_add(b, "<LapRankIncludingDiscos>%d</LapRankIncludingDiscos>\n", d->position);
    for (k = 0; k < c->nlaps; k++) {
        const ResultsLap *l = &c->laps[k];
        buf_add(b, "<Lap num=\"%d\" p=\"%d\" et=\"", k + 1, l->place);
        if (l->et >= 0) buf_add(b, "%.4f", l->et);
        else buf_add(b, "--.---");
        buf_add(b, "\"");
        if (l->s1 > 0 && l->s2 > l->s1) buf_add(b, " s1=\"%.4f\" s2=\"%.4f\" s3=\"%.4f\"", l->s1, l->s2 - l->s1, l->time - l->s2);
        buf_add(b, " fuel=\"%.3f\"%s>", l->fuel, l->pit ? " pit=\"1\"" : "");
        time4(b, l->time);
        buf_add(b, "</Lap>\n");
    }
    if (d->best > 0) buf_add(b, "<BestLapTime>%.4f</BestLapTime>\n", d->best);
    if (race && d->status == 1 && d->finish_t > 0) buf_add(b, "<FinishTime>%.4f</FinishTime>\n", d->finish_t);
    buf_add(b, "<Laps>%d</Laps>\n<Pitstops>%d</Pitstops>\n", d->laps, c->pitstops);
    buf_raw_tag(b, "FinishStatus", finish_text(d->status));
    if (d->status == 2) buf_raw_tag(b, "DNFReason", dnf_text(d->dnf_why));
    if (c->ballast > 0.0f) buf_add(b, "<PenaltyMass>%.1f</PenaltyMass>\n", (double)c->ballast);
    if (c->nlaps > 0 && (c->laps[c->nlaps - 1].ctl & RESULTS_CTL_SET)) {
        /* Each run of laps with the same word, closed at a change and at the last lap (sub_48C600); the player's car, and
           on a server a car its AI held for a departed driver (step 5, the laps of each). */
        int a = 0;
        for (k = 0; k < c->nlaps; k++) {
            unsigned w = c->laps[k].ctl & ~RESULTS_CTL_SET;
            if (k + 1 < c->nlaps && (c->laps[k + 1].ctl & ~RESULTS_CTL_SET) == w) continue;
            {
                char text[192];
                ctl_text(w, text, sizeof(text));
                buf_add(b, "<ControlAndAids startLap=\"%d\" endLap=\"%d\">", a + 1, k + 1);
                buf_add(b, "%s", text);
                buf_add(b, "</ControlAndAids>\n");
            }
            a = k + 1;
        }
    } else if (c->nlaps > 0) {
        buf_add(b, "<ControlAndAids startLap=\"1\" endLap=\"%d\">", c->nlaps);
        buf_add(b, "%s", d->aids[0] ? d->aids : (c->player ? "PlayerControl" : "AIControl"));
        buf_add(b, "</ControlAndAids>\n");
    }
    if (c->ndrivers > 0) {
        /* <Swap> (sub_48C600): when the driver at the wheel is not the vehicle's first, or a lap was driven by another,
           each run of laps of one driver with his name, closed at a change and at the last lap; no line end. */
        int any = strcmp(c->drivers[c->driver_cur], c->drivers[0]) != 0, a = 0;
        for (k = 0; k < c->nlaps && !any; k++) any = c->laps[k].driver != 0;
        for (k = 0; any && k < c->nlaps; k++) {
            int dk = c->laps[k].driver >= 0 && c->laps[k].driver < c->ndrivers ? c->laps[k].driver : 0;
            if (k + 1 < c->nlaps && c->laps[k + 1].driver == c->laps[k].driver) continue;
            buf_add(b, "<Swap startLap=\"%d\" endLap=\"%d\">", a + 1, k + 1);
            buf_text(b, c->drivers[dk]);
            buf_add(b, "</Swap>");
            a = k + 1;
        }
    }
    buf_add(b, "</Driver>\n");
}

static int write_named(const char *dir, const char *suffix, const char *data, size_t size) {
    PlatDate dt;
    char path[PATH_CAP];
    now_local(&dt);
    snprintf(path, sizeof(path), "%s/%04d_%02d_%02d_%02d_%02d_%02d-%02d%s.xml", dir, dt.year, dt.month, dt.day, dt.hour, dt.minute,
             dt.second, game_rand() % 100, suffix);
    if (!write_file(path, data, size)) return 0;
    str_copy(g_last_file, sizeof(g_last_file), path);
    return 1;
}

int results_session_close(const ResultsDriver *d, int n, float clock) {
    Buf block, batch, file;
    char dir[340], path[PATH_CAP];
    int i, most = 0, race = g_ses.kind == 7, wrote = 0;
    if (!g_ses.on) return 0;
    g_ses.on = 0;
    if (!(clock > 5.0f) || !g_wk.on) {
        buf_free(&g_ses.stream);
        return 0;
    }
    memset(&block, 0, sizeof(block));
    memset(&batch, 0, sizeof(batch));
    memset(&file, 0, sizeof(file));
    for (i = 0; i < n; i++) {
        if (d[i].laps > most) most = d[i].laps;
    }
    buf_add(&block, "<%s>\n<DateTime>%lld</DateTime>\n", k_block[g_ses.kind], g_ses.date);
    buf_raw_tag(&block, "TimeString", g_ses.date_str);
    buf_add(&block, "<Laps>%d</Laps>\n<Minutes>%d</Minutes>\n<Stream>\n", g_ses.laps > 0 ? g_ses.laps : 2147483647, (int)(g_ses.minutes + 0.5f));
    if (g_ses.stream.n) buf_add(&block, "%s", g_ses.stream.p);
    buf_add(&block, "</Stream>\n<MostLapsCompleted>%d</MostLapsCompleted>\n", most);
    buf_add(&batch, "// Server or administrator can run batch files by chatting \"/batch <file>\".\r\n"
                    "// This example is a template based on the last session run, and includes\r\n"
                    "// drivers who disconnected before the results were written.\r\n");
    for (i = 0; i < n; i++) {
        const ResCar *c = car_of(d[i].slot);
        if (!c) continue;
        buf_add(&batch, "/editgrid %d %s\r\n", d[i].position, c->name);
        if (c->gone && !g_wk.w.disconnected) continue;
        driver(&block, &d[i], c, race);
    }
    {
        /* The cars that left the session (Boot) last, as they stood: in the BatchTemplate, and in the file with
           Disconnected Results 1. */
        int k, place = n;
        for (k = 0; k < g_cars_room; k++) {
            const ResCar *c = &g_cars[k];
            ResultsDriver r;
            int listed = 0;
            if (!c->used || !c->gone) continue;
            for (i = 0; i < n && !listed; i++) listed = d[i].slot == c->slot;
            if (listed) continue;
            memset(&r, 0, sizeof(r));
            r.slot = c->slot;
            r.position = r.class_position = ++place;
            r.laps = c->nlaps;
            for (i = 0; i < c->nlaps; i++) {
                if (c->laps[i].time > 0 && (!(r.best > 0) || c->laps[i].time < r.best)) r.best = c->laps[i].time;
            }
            buf_add(&batch, "/editgrid %d %s\r\n", r.position, c->name);
            if (g_wk.w.disconnected) driver(&block, &r, c, race);
        }
    }
    buf_add(&block, "</%s>\n", k_block[g_ses.kind]);
    results_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/BatchTemplate%s.ini", dir, g_wk.w.multi_session ? "" : k_suffix[g_ses.kind]);
    write_file(path, batch.p, batch.n);
    if (g_wk.w.multi_session) {
        buf_add(&g_wk.blocks, "%s", block.p);
        g_wk.closed++;
    } else {
        header(&file);
        buf_add(&file, "%s</RaceResults>\n</rFactorXML>\n", block.p);
        rotate(dir, k_suffix[g_ses.kind]);
        wrote = write_named(dir, k_suffix[g_ses.kind], file.p, file.n);
    }
    buf_free(&block);
    buf_free(&batch);
    buf_free(&file);
    buf_free(&g_ses.stream);
    return wrote;
}

void results_weekend_close(void) {
    if (g_wk.on && g_wk.w.multi_session && g_wk.closed > 0) {
        Buf file;
        char dir[340];
        memset(&file, 0, sizeof(file));
        header(&file);
        buf_add(&file, "%s</RaceResults>\n</rFactorXML>\n", g_wk.blocks.p);
        results_dir(dir, sizeof(dir));
        rotate(dir, "");
        write_named(dir, "", file.p, file.n);
        buf_free(&file);
    }
    buf_free(&g_wk.blocks);
    g_wk.on = 0;
    g_wk.closed = 0;
    cars_clear();
    buf_free(&g_ses.stream);
    g_ses.on = 0;
}

const char *results_last_file(void) {
    return g_last_file;
}
