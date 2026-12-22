/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "career.h"

#include "common.h"
#include "fsutil.h"
#include "gamerand.h"
#include "plat.h"
#include "profile.h"
#include "settings.h"
#include "upfile.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <strings.h>

static void strip_comment(char *line) {
    int quoted = 0;
    char *p;
    for (p = line; *p; p++) {
        if (*p == '"') {
            quoted = !quoted;
        } else if (!quoted && p[0] == '/' && p[1] == '/') {
            *p = 0;
            return;
        }
    }
}

static void unquote(char *dst, size_t cap, const char *src) {
    char tmp[256];
    char *t;
    str_copy(tmp, sizeof(tmp), src);
    t = str_trim(tmp);
    if (t[0] == '"') {
        char *end;
        t++;
        end = strchr(t, '"');
        if (end) {
            *end = 0;
        }
    }
    str_copy(dst, cap, t);
}

static int split_key(char *line, char **key, char **value) {
    char *eq = strchr(line, '=');
    if (!eq) {
        return 0;
    }
    *eq = 0;
    *key = str_trim(line);
    *value = eq + 1;
    return 1;
}

/* The menus' copy of the game's reading (upfile_load): each type's levels with their name, description, minimum class,
   Price and ClassScore, its Incremental and ResaleValue; each class's AIList and MaxScoreForClass; BaseVehiclePrice,
   DisplayClassOverride. A type keeps UPG_LEVELS levels at most (the upgrade code's 64). */
int upgrades_load(const char *path, UpgradeSet *set) {
    static UpFile u;
    UpgradeLevel *pool = set->pool;
    int t, k, n = 0;
    memset(set, 0, sizeof(*set));
    str_copy(set->path, sizeof(set->path), path ? path : "");
    upfile_load(&u, path ? path : "");
    pool = xrealloc(pool, sizeof(UpgradeLevel) * (size_t)(u.levels > 0 ? u.levels : 1));
    set->pool = pool;
    set->base_price = u.base_price;
    str_copy(set->display_class, sizeof(set->display_class), u.display_class);
    set->packages = u.packages;
    for (t = 0; t < u.types && set->type_count < UPG_TYPES; t++) {
        UpgradeType *type = &set->types[set->type_count++];
        str_copy(type->name, sizeof(type->name), u.type[t]);
        type->incremental = u.incremental[t];
        type->resale = u.resale[t];
        type->levels = pool + n;
        for (k = 0; k < u.type_levels[t] && k < UPG_LEVELS; k++, n++) {
            UpgradeLevel *l = &pool[n];
            int lv = u.type_first[t] + k;
            memset(l, 0, sizeof(*l));
            str_copy(l->name, sizeof(l->name), upfile_level_name(&u, lv));
            str_copy(l->description, sizeof(l->description), upfile_level_desc(&u, lv));
            str_copy(l->min_class, sizeof(l->min_class), upfile_level_min_class(&u, lv));
            l->price = u.price[lv];
            l->class_score = u.class_score[lv];
        }
        type->level_count = k;
    }
    for (k = 0; k < u.classes && set->class_count < UPG_CLASSES; k++) {
        UpgradeClass *cls = &set->classes[set->class_count++];
        int i;
        memset(cls, 0, sizeof(*cls));
        str_copy(cls->name, sizeof(cls->name), u.cls[k]);
        cls->max_score = u.cls_max[k];
        for (i = 0; i < u.cls_picks[k] && cls->count < UPG_TYPES; i++) {
            str_copy(cls->types[cls->count], sizeof(cls->types[0]), u.pick[u.cls_first[k] + i].type);
            cls->levels[cls->count++] = u.pick[u.cls_first[k] + i].level;
        }
    }
    return 1;
}

/* A class's MaxScoreForClass, else the Prices of its AIList (sub_585C00): each type of the file at the level its AIList
   gives (0 when not listed; held under the type's count), that level's Price, or the Prices of levels 1 to it for an
   Incremental type. */
static int class_max_score(const UpgradeSet *set, const UpgradeClass *cls) {
    int t, k, sum = 0;
    if (cls->max_score >= 0) return cls->max_score;
    for (t = 0; t < set->type_count; t++) {
        const UpgradeType *ty = &set->types[t];
        int lv = 0;
        for (k = 0; k < cls->count; k++) {
            if (strcasecmp(cls->types[k], ty->name) == 0) {
                lv = cls->levels[k];
                break;
            }
        }
        if (lv >= ty->level_count) lv = ty->level_count - 1;
        if (lv < 0) continue;
        if (ty->incremental) {
            for (k = 1; k <= lv; k++) sum += ty->levels[k].price;
        } else {
            sum += ty->levels[lv].price;
        }
    }
    return sum;
}

const char *upgrades_score_class(const UpgradeSet *set, const OwnedVehicle *owned) {
    int t, cur = 0, cursor = 0, score = 0, best, best_d, i;
    if (!set || set->class_count <= 0) return "";
    for (t = 0; t < set->type_count; t++) {
        const UpgradeType *ty = &set->types[t];
        int lv = career_level_installed(owned, ty->name), lo = ty->incremental ? 1 : lv, j;
        for (j = lv; j >= lo; j--) {
            const UpgradeLevel *l;
            if (j < 0 || j >= ty->level_count) continue;
            l = &ty->levels[j];
            score += l->class_score >= 0 ? l->class_score : l->price;
            if (l->min_class[0]) {
                /* The class of that name after the one reached; the list's cursor stays where the search stopped. */
                cursor = set->class_count;
                for (i = cur + 1; i < set->class_count; i++) {
                    if (strcasecmp(set->classes[i].name, l->min_class) == 0) {
                        cur = cursor = i;
                        break;
                    }
                }
            }
        }
    }
    best = cur;
    best_d = abs(class_max_score(set, &set->classes[cur]) - score);
    for (i = cursor + 1; i < set->class_count; i++) {
        int d = abs(class_max_score(set, &set->classes[i]) - score);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return set->classes[best].name;
}

const char *upgrades_class(const UpgradeSet *set, const OwnedVehicle *owned, const char *category) {
    static char last[32];
    const char *c, *p, *start;
    size_t n = 0;
    if (set->display_class[0]) return set->display_class;
    c = upgrades_score_class(set, owned);
    if (c[0]) return c;
    /* The last element of the VEH's Category (sub_4760F0: the game keeps "Category,Team" and takes the element before
       the last comma), "Misc" without one; 31 characters at most. */
    start = category && category[0] ? category : "Misc";
    for (p = strchr(start, ','); p; p = strchr(p + 1, ',')) start = p + 1;
    while (*start == ' ') start++;
    while (start[n] && start[n] != ',' && n < sizeof(last) - 1) n++;
    memcpy(last, start, n);
    last[n] = 0;
    return last;
}

/* The game writes a vehicle of the career relative to its own folder, prefix included: File="GAMEDATA\VEHICLES\HAMMER\
   SRGP\IMAGESPACE_RACING\RFACTOR_20.VEH" (spec_menus_avant_piste 4.1). Compared without case, '\' separated. */
void career_relative_file(const Career *career, const char *veh_path, char *out, size_t cap) {
    size_t n = strlen(career->game_root);
    const char *rel = veh_path;
    char *p;
    if (n && strncasecmp(veh_path, career->game_root, n) == 0 && (veh_path[n] == '/' || veh_path[n] == '\\')) {
        rel = veh_path + n;
        while (*rel == '/' || *rel == '\\') {
            rel++;
        }
    }
    str_copy(out, cap, rel);
    for (p = out; *p; p++) {
        if (*p == '/') {
            *p = '\\';
        }
    }
}

void career_full_path(const Career *career, const char *file, char *out, size_t cap) {
    char *p;
    snprintf(out, cap, "%s/%s", career->game_root, file);
    for (p = out; *p; p++) {
        if (*p == '\\') *p = '/';
    }
}

/* A new entry is written in capitals, as the game writes them. */
static void relative_file_new(const Career *career, const char *veh_path, char *out, size_t cap) {
    char *p;
    career_relative_file(career, veh_path, out, cap);
    for (p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

OwnedVehicle *career_owned(Career *career, const char *veh_path) {
    char rel[256];
    int i;
    career_relative_file(career, veh_path, rel, sizeof(rel));
    for (i = 0; i < career->vehicle_count; i++) {
        if (strcasecmp(career->vehicles[i].file, rel) == 0) {
            return &career->vehicles[i];
        }
    }
    return 0;
}

int career_set_player_vehicle(Career *career, const char *veh_path) {
    char rel[256];
    career_relative_file(career, veh_path, rel, sizeof(rel));
    if (strcasecmp(career->single_player_vehicle, rel) == 0) return 0;
    relative_file_new(career, veh_path, career->single_player_vehicle, sizeof(career->single_player_vehicle));
    return 1;
}

static OwnedUpgrade *owned_upgrade(OwnedVehicle *owned, const char *type, int create) {
    int i;
    for (i = 0; i < owned->upgrade_count; i++) {
        if (strcasecmp(owned->upgrades[i].type, type) == 0) {
            return &owned->upgrades[i];
        }
    }
    if (!create || owned->upgrade_count >= UPG_TYPES) {
        return 0;
    }
    memset(&owned->upgrades[owned->upgrade_count], 0, sizeof(OwnedUpgrade));
    str_copy(owned->upgrades[owned->upgrade_count].type, 48, type);
    return &owned->upgrades[owned->upgrade_count++];
}

int career_level_owned(const OwnedVehicle *owned, const char *type, int level) {
    int i;
    if (level == 0) {
        return 1;
    }
    if (!owned || level < 0 || level >= 64) {
        return 0;
    }
    for (i = 0; i < owned->upgrade_count; i++) {
        if (strcasecmp(owned->upgrades[i].type, type) == 0) {
            return (owned->upgrades[i].mask[level >> 5] >> (level & 31)) & 1;
        }
    }
    return 0;
}

int career_level_installed(const OwnedVehicle *owned, const char *type) {
    int i;
    if (!owned) {
        return 0;
    }
    for (i = 0; i < owned->upgrade_count; i++) {
        if (strcasecmp(owned->upgrades[i].type, type) == 0) {
            return owned->upgrades[i].installed;
        }
    }
    return 0;
}

/* The game's conversion (sub_433340, spec_carriere 2.1): to the nearest, ties to even. */
static int round_money(float value) {
    return career_round(value);
}

static float depreciation(const OwnedVehicle *owned) {
    float dep = 0.78f - sqrtf((float)(unsigned)owned->meters_driven * 1e-8f);
    return dep > 0.025f ? dep : 0.025f;
}

/* Resale as computed by the game: depreciation from distance driven, 9% for a free car, 80% back on upgrades. */
int career_selling_price(const OwnedVehicle *owned, int base_price, const UpgradeSet *set) {
    float dep;
    int price;
    int t, level;
    if (!owned) {
        return 0;
    }
    dep = depreciation(owned);
    price = round_money((owned->free_vehicle ? 0.09f : 1.0f) * dep * (float)base_price);
    for (t = 0; set && t < set->type_count; t++) {
        for (level = set->types[t].level_count - 1; level > 1; level--) {
            if (career_level_owned(owned, set->types[t].name, level)) {
                price += round_money((float)set->types[t].levels[level].price * dep * 0.8f);
            }
        }
    }
    return price;
}

/* A new owned vehicle at the end of the list, cleared: the list grows, no bound (as the game's). */
static OwnedVehicle *new_owned(Career *career) {
    OwnedVehicle *owned;
    if (career->vehicle_count >= career->vehicle_cap) {
        career->vehicle_cap = career->vehicle_cap ? career->vehicle_cap * 2 : 16;
        career->vehicles = xrealloc(career->vehicles, (size_t)career->vehicle_cap * sizeof(OwnedVehicle));
    }
    owned = &career->vehicles[career->vehicle_count++];
    memset(owned, 0, sizeof(*owned));
    return owned;
}

static OwnedVehicle *add_owned(Career *career, const char *veh_path, int price, int free_vehicle) {
    OwnedVehicle *owned;
    unsigned char *used;
    int n = career->vehicle_count;
    int id = 0;
    int i;
    /* The smallest ID >= 0 no owned vehicle uses (sub_474570, spec_carriere 2.10): one of 0..n is free; a mark for each
       of them, the same ID as the game's search in one pass (a mod's every car can be owned). */
    used = xmalloc((size_t)n + 1);
    memset(used, 0, (size_t)n + 1);
    for (i = 0; i < n; i++) {
        if (career->vehicles[i].id >= 0 && career->vehicles[i].id <= n) used[career->vehicles[i].id] = 1;
    }
    while (used[id]) id++;
    free(used);
    owned = new_owned(career);
    owned->id = id;
    relative_file_new(career, veh_path, owned->file, sizeof(owned->file));
    owned->money_spent = price;
    owned->free_vehicle = free_vehicle;
    return owned;
}

static void grant_starting_vehicles(Career *career, const Rfm *rfm, const VehicleDeal *deals, int deal_count) {
    int line;
    /* The game's sequence goes on (it is seeded when the mod loads, apps.c open_mod; the port seeded it here with the
       clock before the game's generator). */
    for (line = 0; line < rfm->starting_vehicle_count; line++) {
        char names[8][48];
        int count = 0;
        const char *p = rfm->starting_vehicles[line];
        int pick, d;
        while (*p && count < 8) {
            size_t n = 0;
            while (*p == ' ' || *p == ',' || *p == '\t') {
                p++;
            }
            while (p[n] && p[n] != ',' && p[n] != ' ' && p[n] != '\t' && n + 1 < 48) {
                n++;
            }
            if (n) {
                int known = 0;
                memcpy(names[count], p, n);
                names[count][n] = 0;
                if (n > 4 && strcasecmp(names[count] + n - 4, ".veh") == 0) {
                    names[count][n - 4] = 0;
                }
                /* Only a word naming exactly the file of a known vehicle stays in the draw (sub_474BE0). */
                for (d = 0; d < deal_count && !known; d++) known = strcasecmp(deals[d].stem, names[count]) == 0;
                if (known) count++;
            }
            p += n;
        }
        if (!count) {
            continue;
        }
        pick = game_rand() % count;
        for (d = 0; d < deal_count; d++) {
            if (strcasecmp(deals[d].stem, names[pick]) == 0 && !career_owned(career, deals[d].path)) {
                add_owned(career, deals[d].path, 0, 1);
                break;
            }
        }
    }
}

static void parse_pair(const char *value, float out[2]) {
    const char *p = strchr(value, '(');
    p = p ? p + 1 : value;
    out[0] = strtof(p, (char **)&p);
    while (*p == ',' || *p == ' ') {
        p++;
    }
    out[1] = strtof(p, 0);
}

/* Text kept as read (lines the port does not model), grown by appending lines. */
static void keep_line(char **buf, size_t *len, const char *line) {
    size_t n = strlen(line);
    char *grown = realloc(*buf, *len + n + 2);
    if (!grown) return;
    *buf = grown;
    memcpy(*buf + *len, line, n);
    (*buf)[*len + n] = '\n';
    *len += n + 1;
    (*buf)[*len] = 0;
}

typedef enum { SEC_NONE, SEC_CAREER, SEC_VEHICLE, SEC_SEASON, SEC_SEASON_SUB, SEC_TRACKSTAT, SEC_OTHER } Section;

/* One line of a [CAREERSEASON] block (spec_reglages E.3): the season's state and the 26 championship options. */
static void season_key(CareerSeason *season, const char *key, const char *value) {
    int i, real;
    if (strcasecmp(key, "Name") == 0) unquote(season->name, sizeof(season->name), value);
    else if (strcasecmp(key, "SeasonStatus") == 0) season->status = atoi(value);
    else if (strcasecmp(key, "RaceSession") == 0) season->race_session = atoi(value);
    else if (strcasecmp(key, "RaceOver") == 0) season->race_over = atoi(value);
    else if (strcasecmp(key, "CurrentRace") == 0) season->current_race = atoi(value);
    else if (strcasecmp(key, "PlayerVehicleID") == 0) season->player_vehicle = atoi(value);
    else {
        for (i = 0; i < SEASON_KEYS; i++) {
            if (strcasecmp(key, settings_season_key(i, &real)) == 0) {
                season->set[i] = (float)atof(value);
                season->have[i] = 1;
                return;
            }
        }
    }
}

/* An entry reset (sub_46D8D0): no race, no points, no control, inactive; the names and OriginalGridPosition stay. */
static void entry_reset(SeasonEntry *e) {
    int r;
    for (r = 0; r < SEASON_RACES; r++) {
        e->finish_pos[r] = -1;
        e->finish_pts[r] = -1.0f;
    }
    e->points = 0;
    e->points_pos = 0;
    e->poles = 0;
    e->cur_grid = 0;
    e->control = -1;
    e->active = 0;
}

static CareerSeason *new_season(Career *career) {
    CareerSeason *season;
    int i;
    if (career->season_count >= career->season_cap) {
        career->season_cap = career->season_cap ? career->season_cap * 2 : 4;
        career->seasons = xrealloc(career->seasons, (size_t)career->season_cap * sizeof(CareerSeason));
    }
    season = &career->seasons[career->season_count++];
    memset(season, 0, sizeof(*season));
    /* A new season (the game's constructor sub_470D60): no name, status 0, no race yet, first session, its entries
       reset (OriginalGridPosition, which the game leaves as it was, 0 here). */
    season->current_race = -1;
    season->race_session = 1;
    season->player_vehicle = -1;
    for (i = 0; i < SEASON_KEYS; i++) season->set[i] = settings_season_default(i);
    season->entry = xmalloc(SEASON_ENTRIES * sizeof(SeasonEntry));
    memset(season->entry, 0, SEASON_ENTRIES * sizeof(SeasonEntry));
    for (i = 0; i < SEASON_ENTRIES; i++) entry_reset(&season->entry[i]);
    return season;
}

static void season_free(CareerSeason *season) {
    free(season->entry);
    season->entry = 0;
}

/* The season at rank i taken out of the list (sub_470350): the others move up. */
static void season_remove(Career *career, int i) {
    season_free(&career->seasons[i]);
    memmove(&career->seasons[i], &career->seasons[i + 1], (size_t)(career->season_count - i - 1) * sizeof(CareerSeason));
    career->season_count--;
}

/* A line of an entry block as the game's reader sees it (sub_60AE60, spec_championnat 13 No. 2): blanks and CR / LF
   off at both ends; outside quotes in capitals, the blanks inside parentheses taken out and "//" a comment; inside
   quotes as it is. */
static void entry_norm(const char *in, char *out, size_t cap) {
    size_t n = 0;
    int quoted = 0, paren = 0;
    while (*in == ' ' || *in == '\t') in++;
    for (; *in && n + 1 < cap; in++) {
        char c = *in;
        if (c == '\r' || c == '\n') continue;
        if (c == '"') {
            quoted = !quoted;
        } else if (!quoted) {
            if (c == '/' && in[1] == '/') break;
            if (c == '(') paren++;
            else if (c == ')' && paren > 0) paren--;
            else if (paren > 0 && (c == ' ' || c == '\t')) continue;
            c = (char)toupper((unsigned char)c);
        }
        out[n++] = c;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
    out[n] = 0;
}

/* A string value: the text up to the next quote when it starts with one, else the value as read. */
static void entry_string(const char *value, char *out, size_t cap) {
    const char *end;
    if (*value == '"') {
        value++;
        end = strchr(value, '"');
        if (!end) end = value + strlen(value);
    } else {
        end = value + strlen(value);
    }
    if ((size_t)(end - value) >= cap) end = value + cap - 1;
    memcpy(out, value, (size_t)(end - value));
    out[end - value] = 0;
}

static int entry_int(const char *value) {
    if (*value == '(') value++;
    return atoi(value);
}

/* FinishPosition / FinishPoints of race n: the name anywhere in the line, its number (n <= 47) made again with two
   digits at least, which must be the whole key ("FinishPosition5=3" is not read, "FinishPosition05=3" is). */
static int entry_race_key(const char *line, const char *key, const char *name) {
    const char *p = strstr(line, name);
    char want[48];
    int n;
    if (!p) return -1;
    p += strlen(name);
    if (!isdigit((unsigned char)*p)) return -1;
    n = atoi(p);
    if (n < 0 || n >= SEASON_RACES) return -1;
    snprintf(want, sizeof(want), "%s%02d", name, n);
    return strcmp(want, key) == 0 ? n : -1;
}

/* One line of a [PLAYER] / [OPPONENTnn] block (sub_46D490), already normalized. */
static void entry_line(SeasonEntry *e, const char *line) {
    const char *eq = strchr(line, '=');
    char key[64];
    const char *value;
    size_t n;
    int r;
    if (!eq) return;
    n = (size_t)(eq - line);
    if (n >= sizeof(key)) return;
    memcpy(key, line, n);
    key[n] = 0;
    value = eq + 1;
    if (strcmp(key, "NAME") == 0) entry_string(value, e->name, sizeof(e->name));
    else if (strcmp(key, "VEHFILE") == 0) entry_string(value, e->veh_file, sizeof(e->veh_file));
    else if (strcmp(key, "RCDFILE") == 0) entry_string(value, e->rcd_file, sizeof(e->rcd_file));
    else if ((r = entry_race_key(line, key, "FINISHPOSITION")) >= 0) e->finish_pos[r] = entry_int(value);
    else if ((r = entry_race_key(line, key, "FINISHPOINTS")) >= 0) e->finish_pts[r] = (float)atof(value);
    else if (strcmp(key, "SEASONPOINTS") == 0) e->points = (float)atof(value);
    else if (strcmp(key, "POINTSPOSITION") == 0) e->points_pos = entry_int(value);
    else if (strcmp(key, "POLESTAKEN") == 0) e->poles = entry_int(value);
    else if (strcmp(key, "ORIGINALGRIDPOSITION") == 0) e->orig_grid = entry_int(value);
    else if (strcmp(key, "CURRENTGRIDPOSITION") == 0) e->cur_grid = entry_int(value);
    else if (strcmp(key, "CONTROLTYPE") == 0) e->control = entry_int(value);
    else if (strcmp(key, "ACTIVE") == 0) e->active = (unsigned char)(entry_int(value) != 0);
}

/* The entry a block's header names: [PLAYER], or [OPPONENT<n>] the opponent entry n (the game does not bound n; the
   port ignores one past the last). 0 for another header. */
static SeasonEntry *entry_of_header(CareerSeason *season, const char *trim) {
    if (!season) return 0;
    if (strncasecmp(trim, "[PLAYER]", 8) == 0) return &season->entry[SEASON_PLAYER];
    if (strncasecmp(trim, "[OPPONENT", 9) == 0 && isdigit((unsigned char)trim[9])) {
        int n = atoi(trim + 9);
        return n >= 0 && n < SEASON_PLAYER ? &season->entry[n] : 0;
    }
    return 0;
}

int career_season_opponents(const CareerSeason *season) {
    int i, n = 0;
    for (i = 0; season && season->entry && i < SEASON_PLAYER; i++) n += season->entry[i].active != 0;
    return n;
}

/* sub_5BD740 (and sub_5BD6C0 with the thousands): rounded to one decimal, ".0" taken off. */
void career_number(float value, int thousands, char *out, size_t cap) {
    char raw[64], *dot;
    size_t n, i, start, o = 0;
    snprintf(raw, sizeof(raw), "%.1f", value);
    n = strlen(raw);
    if (n >= 2 && strcmp(raw + n - 2, ".0") == 0) raw[n -= 2] = 0;
    if (strcmp(raw, "-0") == 0) str_copy(raw, sizeof(raw), "0");
    if (!thousands) {
        str_copy(out, cap, raw);
        return;
    }
    dot = strchr(raw, '.');
    start = raw[0] == '-' ? 1 : 0;
    n = dot ? (size_t)(dot - raw) : strlen(raw);
    for (i = 0; raw[i] && o + 1 < cap; i++) {
        if (i > start && i < n && (n - i) % 3 == 0) {
            out[o++] = ',';
            if (o + 1 >= cap) break;
        }
        out[o++] = raw[i];
    }
    out[o] = 0;
}

/* A [PLAYERTRACKSTAT] track of that name (without case), made at the end when absent (make). */
static CareerTrack *track_find(Career *career, const char *name, const char *file, int make) {
    int i;
    CareerTrack *t;
    for (i = 0; i < career->track_count; i++) {
        if (strcasecmp(career->tracks[i].name, name) == 0) return &career->tracks[i];
    }
    if (!make) return 0;
    if (career->track_count >= career->track_cap) {
        career->track_cap = career->track_cap ? career->track_cap * 2 : 8;
        career->tracks = xrealloc(career->tracks, (size_t)career->track_cap * sizeof(CareerTrack));
    }
    t = &career->tracks[career->track_count++];
    memset(t, 0, sizeof(*t));
    str_copy(t->name, sizeof(t->name), name);
    str_copy(t->file, sizeof(t->file), file ? file : "");
    return t;
}

/* A class record of the track, made (laps 0, times -1) when absent. */
static CareerClassRecord *track_record(CareerTrack *t, const char *cls) {
    int i;
    CareerClassRecord *r;
    for (i = 0; i < t->rec_count; i++) {
        if (strcasecmp(t->rec[i].cls, cls) == 0) return &t->rec[i];
    }
    t->rec = xrealloc(t->rec, (size_t)(t->rec_count + 1) * sizeof(CareerClassRecord));
    r = &t->rec[t->rec_count++];
    memset(r, 0, sizeof(*r));
    str_copy(r->cls, sizeof(r->cls), cls);
    r->best = r->qual = r->race = -1.0f;
    return r;
}

/* One line of a [PLAYERTRACKSTAT] block (sub_4734E0): Trackname, TrackFile, the old TotalNumLaps / BestLapTime ("*"),
   ClassRecord="<class>",laps,best,qualifying,race (four values, else the line is ignored). A block whose track is
   already known is dropped. */
static void track_line(Career *career, CareerTrack **cur, int *drop, char *name_pending, const char *key, const char *value) {
    if (strcasecmp(key, "TrackName") == 0) {
        char name[96];
        unquote(name, sizeof(name), value);
        *drop = track_find(career, name, 0, 0) != 0;
        *cur = *drop ? 0 : track_find(career, name, "", 1);
        (void)name_pending;
    } else if (!*cur) {
        return;
    } else if (strcasecmp(key, "TrackFile") == 0) {
        unquote((*cur)->file, sizeof((*cur)->file), value);
    } else if (strcasecmp(key, "TotalNumLaps") == 0) {
        int n = atoi(value);
        if (n >= 0) track_record(*cur, "*")->laps = n;
    } else if (strcasecmp(key, "BestLapTime") == 0) {
        float t = (float)atof(value);
        if (t > 0) track_record(*cur, "*")->best = t;
    } else if (strcasecmp(key, "ClassRecord") == 0) {
        char cls[64];
        const char *q = value, *end;
        CareerClassRecord rec;
        int got;
        while (*q == ' ') q++;
        if (*q != '"') return;
        q++;
        end = strchr(q, '"');
        if (!end || (size_t)(end - q) >= sizeof(cls)) return;
        memcpy(cls, q, (size_t)(end - q));
        cls[end - q] = 0;
        got = sscanf(end + 1, ",%d,%f,%f,%f", &rec.laps, &rec.best, &rec.qual, &rec.race);
        if (got != 4) return;
        str_copy(rec.cls, sizeof(rec.cls), cls);
        *track_record(*cur, cls) = rec;
    }
}

/* Reads [CAREER] (every line kept in its order, the keys the port uses also into fields), the [VEHICLE] blocks, the
   [CAREERSEASON] blocks (read up to their first empty line; their [PLAYER] / [OPPONENTnn] blocks kept as read) and
   keeps any other section, such as [PLAYERTRACKSTAT], so that a save writes the file back with them. Lines may end
   with CR LF or LF. */
static void parse_career(Career *career, char *text) {
    OwnedVehicle *owned = 0;
    CareerSeason *season = 0;
    SeasonEntry *entry = 0;
    CareerTrack *track = 0;
    int track_drop = 0;
    size_t head_len = 0;
    Section sec = SEC_NONE;
    int in_upgrades = 0, started = 0;
    char *line = text;
    while (line && *line) {
        char *next = strchr(line, '\n');
        char raw[1280];
        char *trim;
        char *key;
        char *value;
        if (next) {
            *next++ = 0;
        }
        if (line[0] && line[strlen(line) - 1] == '\r') line[strlen(line) - 1] = 0;
        str_copy(raw, sizeof(raw), line);
        trim = str_trim(line);
        if (sec == SEC_SEASON_SUB) {
            /* [PLAYER] / [OPPONENTnn] of a season (sub_46D490): its lines up to its empty line, "}" and comments
               skipped. */
            if (!trim[0]) {
                sec = SEC_SEASON;
            } else if (entry && !(trim[0] == '/' && trim[1] == '/')) {
                char norm[1280];
                entry_norm(raw, norm, sizeof(norm));
                if (norm[0] && norm[strlen(norm) - 1] != '}') entry_line(entry, norm);
            }
            line = next;
            continue;
        }
        if (sec == SEC_SEASON) {
            char copy[512];
            str_copy(copy, sizeof(copy), trim);
            strip_comment(copy);
            if (!str_trim(copy)[0] && !trim[0]) {
                sec = SEC_NONE;
            } else if (strncasecmp(trim, "[PLAYER]", 8) == 0 || strncasecmp(trim, "[OPPONENT", 9) == 0) {
                entry = entry_of_header(season, trim);
                sec = SEC_SEASON_SUB;
            } else if (season && split_key(copy, &key, &value)) {
                season_key(season, key, value);
            }
            line = next;
            continue;
        }
        if (trim[0] == '[') {
            started = 1;
            in_upgrades = 0;
            owned = 0;
            if (strncasecmp(trim, "[CAREER]", 8) == 0) {
                sec = SEC_CAREER;
            } else if (strncasecmp(trim, "[VEHICLE]", 9) == 0) {
                sec = SEC_VEHICLE;
                owned = new_owned(career);
            } else if (strncasecmp(trim, "[CAREERSEASON]", 14) == 0) {
                sec = SEC_SEASON;
                season = new_season(career);
                entry = 0;
            } else if (strncasecmp(trim, "[PLAYERTRACKSTAT]", 17) == 0) {
                sec = SEC_TRACKSTAT;
                track = 0;
                track_drop = 0;
            } else {
                /* A section the game does not know: not read, so not written again (as the game). */
                sec = SEC_OTHER;
            }
        } else if (!started) {
            /* The header line the game puts on top of its text files. */
            keep_line(&career->head, &head_len, raw);
        } else if (sec == SEC_OTHER) {
        } else if (!trim[0]) {
            /* The empty line that ends a vehicle (or that older builds put after [CAREER]). */
            in_upgrades = 0;
        } else if (sec == SEC_TRACKSTAT) {
            char copy[512];
            str_copy(copy, sizeof(copy), trim);
            if (split_key(copy, &key, &value)) track_line(career, &track, &track_drop, 0, key, value);
        } else if (sec == SEC_CAREER) {
            if (split_key(trim, &key, &value)) {
                if (strcasecmp(key, "Experience") == 0) career->experience = atoi(value);
                else if (strcasecmp(key, "Money") == 0) career->money = atoi(value);
                else if (strcasecmp(key, "CurSeasIndex") == 0) career->cur_season = atoi(value);
                else if (strcasecmp(key, "AbortedSeasons") == 0) career->aborted = atoi(value);
                else if (strcasecmp(key, "AIRealism") == 0) career->ai_realism = (float)atof(value);
                else if (strcasecmp(key, "SinglePlayerAIStrength") == 0) career->sp_ai_strength = atoi(value);
                else if (strcasecmp(key, "MultiPlayerAIStrength") == 0) career->mp_ai_strength = atoi(value);
                else if (strcasecmp(key, "TotalLaps") == 0) career->total_laps = atoi(value);
                else if (strcasecmp(key, "TotalRaces") == 0) career->total_races = atoi(value);
                else if (strcasecmp(key, "TotalRacesWithAI") == 0) career->total_races_ai = atoi(value);
                else if (strcasecmp(key, "TotalPointsScored") == 0) career->total_points = (float)atof(value);
                else if (strcasecmp(key, "TotalChampionships") == 0) career->total_champ = atoi(value);
                else if (strcasecmp(key, "TotalWins") == 0) career->total_wins = atoi(value);
                else if (strcasecmp(key, "TotalPoles") == 0) career->total_poles = atoi(value);
                else if (strcasecmp(key, "TotalLapRecords") == 0) career->total_lap_records = atoi(value);
                else if (strcasecmp(key, "AvgStartPosition") == 0) career->avg_start = (float)atof(value);
                else if (strcasecmp(key, "AvgFinishPosition") == 0) career->avg_finish = (float)atof(value);
                else if (strcasecmp(key, "AvgRaceDistance") == 0) career->avg_dist = (float)atof(value);
                else if (strcasecmp(key, "AvgOpponentStrength") == 0) career->avg_opp = (float)atof(value);
                else if (strcasecmp(key, "SinglePlayerVehicle") == 0) unquote(career->single_player_vehicle, sizeof(career->single_player_vehicle), value);
                else if (strcasecmp(key, "SinglePlayerFilter") == 0) unquote(career->sp_filter, sizeof(career->sp_filter), value);
                else if (strcasecmp(key, "MultiPlayerFilter") == 0) unquote(career->mp_filter, sizeof(career->mp_filter), value);
            }
        } else if (strncasecmp(trim, "UpgradeList:", 12) == 0) {
            in_upgrades = owned != 0;
        } else if (split_key(trim, &key, &value)) {
            if (in_upgrades && owned && owned->upgrade_count < UPG_TYPES) {
                OwnedUpgrade *up = &owned->upgrades[owned->upgrade_count++];
                memset(up, 0, sizeof(*up));
                str_copy(up->type, sizeof(up->type), key);
                up->installed = atoi(value);
                value = strchr(value, ',');
                if (value) {
                    up->mask[0] = (uint32_t)strtoul(value + 1, &value, 10);
                    if (*value == ',') {
                        up->mask[1] = (uint32_t)strtoul(value + 1, 0, 10);
                    }
                }
            } else if (owned) {
                if (strcasecmp(key, "ID") == 0) owned->id = atoi(value);
                else if (strcasecmp(key, "File") == 0) unquote(owned->file, sizeof(owned->file), value);
                else if (strcasecmp(key, "Skin") == 0) unquote(owned->skin, sizeof(owned->skin), value);
                else if (strcasecmp(key, "MetersDriven") == 0) owned->meters_driven = atoi(value);
                else if (strcasecmp(key, "MoneySpent") == 0) owned->money_spent = atoi(value);
                else if (strcasecmp(key, "FreeVehicle") == 0) owned->free_vehicle = atoi(value);
                else if (strcasecmp(key, "Seat") == 0) parse_pair(value, owned->seat);
                else if (strcasecmp(key, "Mirror") == 0) parse_pair(value, owned->mirror);
            }
        }
        line = next;
    }
}

const CareerSeason *career_current_season(const Career *career) {
    return career->cur_season >= 0 && career->cur_season < career->season_count ? &career->seasons[career->cur_season] : 0;
}

CareerSeason *career_current_season_rw(Career *career) {
    return career->cur_season >= 0 && career->cur_season < career->season_count ? &career->seasons[career->cur_season] : 0;
}

void career_season_from_settings(Career *career) {
    CareerSeason *season = career_current_season_rw(career);
    int i;
    for (i = 0; season && i < SEASON_KEYS; i++) {
        season->set[i] = settings_season_value(i);
        season->have[i] = 1;
    }
}

/* The championship options of the current season into the settings (or a new season's values without one). */
void career_season_to_settings(const Career *career) {
    const CareerSeason *season = career_current_season(career);
    settings_season_fill(season ? season->set : 0, season ? season->have : 0);
}

/* A [CAREER] integer counter by its key (TotalChampionships...). */
void career_counter_add(Career *career, const char *key, int delta) {
    int *f = strcasecmp(key, "TotalChampionships") == 0 ? &career->total_champ : strcasecmp(key, "TotalWins") == 0 ? &career->total_wins : 0;
    if (f) *f += delta;
}

void career_add_exp(Career *career, int d) {
    long long v = (long long)career->experience + d;
    career->experience = v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int)v;
}

void career_add_money(Career *career, int d) {
    long long v = (long long)career->money + d;
    career->money = v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int)v;
}

int career_round(float v) {
    if (!(v >= -2147483648.0f && v < 2147483648.0f)) return INT32_MIN;
    return (int)lrintf(v);
}

void career_pay(Career *career, int pair, float v) {
    float e = career->mult[2 * pair] * v, m = career->mult[2 * pair + 1] * v;
    career_add_exp(career, career_round(e));
    career_add_money(career, career_round(m));
}

void career_set_mults(Career *career, const char *(*key)(const char *name)) {
    static const char *const names[2 * CAREER_PAYS] = {
        "LapExpMult", "LapMoneyMult", "FineExpMult", "FineMoneyMult", "ChampExpMult", "ChampMoneyMult",
        "PoleSingleExpMult", "PoleSingleMoneyMult", "PoleCareerExpMult", "PoleCareerMoneyMult", "PoleMultiExpMult", "PoleMultiMoneyMult",
        "WinSingleExpMult", "WinSingleMoneyMult", "WinCareerExpMult", "WinCareerMoneyMult", "WinMultiExpMult", "WinMultiMoneyMult",
        "PointsSingleExpMult", "PointsSingleMoneyMult", "PointsCareerExpMult", "PointsCareerMoneyMult", "PointsMultiExpMult", "PointsMultiMoneyMult",
    };
    const char *b = key ? key("BaseCreditMult") : 0;
    float base = b ? (float)atof(b) : 1.0f;
    int i;
    for (i = 0; i < 2 * CAREER_PAYS; i++) {
        const char *v = key ? key(names[i]) : 0;
        career->mult[i] = (v ? (float)atof(v) : 1.0f) * base;
    }
}

void career_track_session(Career *career, const char *track, const char *track_file, const char *cls, int laps, float best, int kind) {
    int k;
    if (track && track[0]) {
        CareerTrack *t = track_find(career, track, track_file, 1);
        for (k = 0; k < 2; k++) {
            CareerClassRecord *r;
            if (k == 1 && (!cls || !cls[0])) break;
            r = track_record(t, k == 0 ? "*" : cls);
            r->laps += laps;
            if (best > 0) {
                if (r->best <= 0 || r->best > best) r->best = best;
                if (kind == 5 && (r->qual <= 0 || r->qual > best)) r->qual = best;
                if (kind == 7 && (r->race <= 0 || r->race > best)) r->race = best;
            }
        }
    }
    career->total_laps += laps;
}

int career_create_season(Career *career, const char *name, int vehicle_id, const char *player, const char *veh_file, int opponents,
                         const SeasonDrawn *drawn, int drawn_n) {
    CareerSeason *season;
    SeasonEntry *pe;
    int i, k;
    /* The first season of that name still running (status 2) is removed first (sub_472BE0); finished ones stay. */
    for (i = 0; i < career->season_count; i++) {
        if (career->seasons[i].status == 2 && strcasecmp(career->seasons[i].name, name) == 0) {
            season_remove(career, i);
            break;
        }
    }
    season = new_season(career);
    str_copy(season->name, sizeof(season->name), name);
    season->status = 2;
    season->current_race = 0;
    season->player_vehicle = vehicle_id;
    /* Its options are the championship's (CHAMP) values: the next save writes them (the current season's). */
    for (i = 0; i < SEASON_KEYS; i++) {
        season->set[i] = settings_season_value(i);
        season->have[i] = 1;
    }
    season->set[21] = (float)opponents;
    /* Every entry reset (sub_46D8D0), then the player and the opponents drawn (sub_4727F0). */
    for (i = 0; i < SEASON_ENTRIES; i++) entry_reset(&season->entry[i]);
    pe = &season->entry[SEASON_PLAYER];
    str_copy(pe->name, 32, player ? player : "");
    str_copy(pe->veh_file, sizeof(pe->veh_file), veh_file ? veh_file : "");
    pe->rcd_file[0] = 0;
    pe->orig_grid = pe->cur_grid = opponents;
    pe->control = 0;
    pe->active = 1;
    for (k = 0; k < opponents && k < drawn_n && k < SEASON_PLAYER; k++) {
        SeasonEntry *e = &season->entry[k];
        str_copy(e->name, sizeof(e->name), drawn[k].driver ? drawn[k].driver : "");
        str_copy(e->veh_file, sizeof(e->veh_file), drawn[k].veh_file ? drawn[k].veh_file : "");
        e->rcd_file[0] = 0;
        e->orig_grid = e->cur_grid = k;
        e->control = 1;
        e->active = 1;
    }
    career->cur_season = career->season_count - 1;
    return 1;
}

int career_seasons_using(const Career *career, const char *veh_file) {
    int i, n = 0;
    for (i = 0; veh_file && i < career->season_count; i++) {
        const CareerSeason *s = &career->seasons[i];
        if (s->status != 3 && strcasecmp(s->entry[SEASON_PLAYER].veh_file, veh_file) == 0) n++;
    }
    return n;
}

void career_remove_seasons_using(Career *career, const char *veh_file) {
    int i;
    for (i = 0; veh_file && i < career->season_count; i++) {
        const CareerSeason *s = &career->seasons[i];
        if (s->status != 3 && strcasecmp(s->entry[SEASON_PLAYER].veh_file, veh_file) == 0) {
            season_remove(career, i);
            i--;
        }
    }
}

int career_season_index(const Career *career, const char *name, int status) {
    int i;
    for (i = 0; name && i < career->season_count; i++) {
        if ((status < 0 || career->seasons[i].status == status) && strcasecmp(career->seasons[i].name, name) == 0) return i;
    }
    return -1;
}

/* The game's sort of a list by name (sub_470570, its merge sub_46EFC0, its test sub_46D430): the list split after its
   first half (count / 2 entries), each half sorted, then merged taking the left entry when its name comes first without
   case and the right one otherwise (two equal names come out right first). idx holds n entries' indices, name(i) their
   names; tmp has room for n. */
static void name_sort(int *idx, int *tmp, int n, const char *(*name)(const void *ctx, int i), const void *ctx) {
    int h = n / 2, a = 0, b = h, k = 0;
    if (n < 2) return;
    name_sort(idx, tmp, h, name, ctx);
    name_sort(idx + h, tmp, n - h, name, ctx);
    while (a < h && b < n) tmp[k++] = strcasecmp(name(ctx, idx[a]), name(ctx, idx[b])) < 0 ? idx[a++] : idx[b++];
    while (a < h) tmp[k++] = idx[a++];
    while (b < n) tmp[k++] = idx[b++];
    memcpy(idx, tmp, (size_t)n * sizeof(int));
}

static const char *track_name_at(const void *ctx, int i) {
    return ((const CareerTrack *)ctx)[i].name;
}

static const char *record_name_at(const void *ctx, int i) {
    return ((const CareerClassRecord *)ctx)[i].cls;
}

void career_track_stats(const Career *career, void (*fn)(void *ctx, const char *track, const CareerClassRecord *rec), void *ctx) {
    int i, k, most = career->track_count;
    int *order, *rec, *tmp;
    for (i = 0; i < career->track_count; i++) {
        if (career->tracks[i].rec_count > most) most = career->tracks[i].rec_count;
    }
    if (most <= 0) return;
    order = xmalloc((size_t)most * 3 * sizeof(int));
    rec = order + most;
    tmp = rec + most;
    /* The statistics page sorts the tracks by their name, then each track's records by their class (sub_472010 at
       sub_4CDBF0's start): "*" before "2006 rF3", "BMW 2007", "rtSchool" (real game, 21 November 2026). */
    for (i = 0; i < career->track_count; i++) order[i] = i;
    name_sort(order, tmp, career->track_count, track_name_at, career->tracks);
    for (i = 0; i < career->track_count; i++) {
        const CareerTrack *t = &career->tracks[order[i]];
        fn(ctx, t->name, 0);
        for (k = 0; k < t->rec_count; k++) rec[k] = k;
        name_sort(rec, tmp, t->rec_count, record_name_at, t->rec);
        for (k = 0; k < t->rec_count; k++) fn(ctx, t->name, &t->rec[rec[k]]);
    }
    free(order);
}

/* The career file grows as text; every line ends with CR LF, as the game writes it. */
typedef struct Out {
    char *buf;
    size_t n, cap;
} Out;

static void out_text(Out *o, const char *text, size_t n) {
    if (o->n + n + 1 > o->cap) {
        o->cap = (o->n + n + 1) * 2;
        o->buf = xrealloc(o->buf, o->cap);
    }
    memcpy(o->buf + o->n, text, n);
    o->n += n;
    o->buf[o->n] = 0;
}

static void out_line(Out *o, const char *fmt, ...) {
    char line[1280];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
    out_text(o, line, (size_t)n);
    out_text(o, "\r\n", 2);
}

/* Lines kept as read ('\n' separated in memory). */
static void out_lines(Out *o, const char *text) {
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        out_text(o, p, n);
        out_text(o, "\r\n", 2);
        p = nl ? nl + 1 : 0;
    }
}

int career_save(const Career *career) {
    Out o;
    int i, u, ok;
    memset(&o, 0, sizeof(o));
    if (career->head) out_lines(&o, career->head);
    out_line(&o, "[CAREER]");
    {
        /* The 22 keys in the game's order and formats (sub_46F310); AIRealism and the AI strengths are those of the
           player file when it gives them (the game copies them at each save, spec_reglages E.3). */
        float v;
        char pts[48];
        out_line(&o, "Experience=%d", career->experience);
        out_line(&o, "Money=%d", career->money);
        out_line(&o, "CurSeasIndex=%d", career->cur_season);
        out_line(&o, "SinglePlayerVehicle=\"%s\"", career->single_player_vehicle);
        out_line(&o, "SinglePlayerFilter=\"%s\"", career->sp_filter);
        out_line(&o, "MultiPlayerFilter=\"%s\"", career->mp_filter);
        v = settings_value("AI Realism", NAN);
        out_line(&o, "AIRealism=%.4f", isnan(v) ? career->ai_realism : v);
        v = settings_value("QUICK AI Driver Strength", NAN);
        out_line(&o, "SinglePlayerAIStrength=%ld", isnan(v) ? (long)career->sp_ai_strength : lrintf(v));
        v = settings_value("MULTI AI Driver Strength", NAN);
        out_line(&o, "MultiPlayerAIStrength=%ld", isnan(v) ? (long)career->mp_ai_strength : lrintf(v));
        out_line(&o, "AbortedSeasons=%d", career->aborted);
        out_line(&o, "TotalLaps=%d", career->total_laps);
        out_line(&o, "TotalRaces=%d", career->total_races);
        out_line(&o, "TotalRacesWithAI=%d", career->total_races_ai);
        career_number(career->total_points, 0, pts, sizeof(pts));
        out_line(&o, "TotalPointsScored=%s", pts);
        out_line(&o, "TotalChampionships=%d", career->total_champ);
        out_line(&o, "TotalWins=%d", career->total_wins);
        out_line(&o, "TotalPoles=%d", career->total_poles);
        out_line(&o, "TotalLapRecords=%d", career->total_lap_records);
        out_line(&o, "AvgStartPosition=%f", career->avg_start);
        out_line(&o, "AvgFinishPosition=%f", career->avg_finish);
        out_line(&o, "AvgRaceDistance=%f", career->avg_dist);
        out_line(&o, "AvgOpponentStrength=%f", career->avg_opp);
    }
    for (i = 0; i < career->vehicle_count; i++) {
        const OwnedVehicle *v = &career->vehicles[i];
        out_line(&o, "[VEHICLE]");
        out_line(&o, "ID=%d", v->id);
        out_line(&o, "File=\"%s\"", v->file);
        out_line(&o, "Skin=\"%s\"", v->skin);
        out_line(&o, "MetersDriven=%d", v->meters_driven);
        out_line(&o, "MoneySpent=%d", v->money_spent);
        out_line(&o, "FreeVehicle=%d", v->free_vehicle);
        out_line(&o, "Seat=(%.3f,%.3f)", v->seat[0], v->seat[1]);
        out_line(&o, "Mirror=(%.3f,%.3f)", v->mirror[0], v->mirror[1]);
        out_line(&o, "UpgradeList:");
        for (u = 0; u < v->upgrade_count; u++) {
            /* sub_585740: the type, its installed level and the two words of its owned levels, as signed numbers. */
            out_line(&o, "%s=%d,%d,%d", v->upgrades[u].type, v->upgrades[u].installed, (int)v->upgrades[u].mask[0],
                     (int)v->upgrades[u].mask[1]);
        }
        out_line(&o, "");
    }
    /* Season blocks as the game writes them (spec_reglages E.3); the current season gets the championship options
       of the settings first, the others keep theirs. */
    for (i = 0; i < career->season_count; i++) {
        const CareerSeason *season = &career->seasons[i];
        int k, real;
        out_line(&o, "[CAREERSEASON]");
        out_line(&o, "Name=\"%s\"", season->name);
        out_line(&o, "SeasonStatus=%d", season->status);
        out_line(&o, "RaceSession=%d", season->race_session);
        out_line(&o, "RaceOver=%d", season->race_over ? 1 : 0);
        out_line(&o, "CurrentRace=%d", season->current_race);
        out_line(&o, "PlayerVehicleID=%d", season->player_vehicle);
        out_line(&o, "// Season championship settings (these override the plr file values)");
        for (k = 0; k < SEASON_KEYS; k++) {
            const char *key = settings_season_key(k, &real);
            float v = i == career->cur_season ? settings_season_value(k) : season->set[k];
            if (real) out_line(&o, "%s=%f", key, v);
            else out_line(&o, "%s=%d", key, (int)lrintf(v));
        }
        /* [PLAYER] always, then each active opponent by its entry's number (sub_46D730). */
        for (k = -1; k < SEASON_PLAYER; k++) {
            const SeasonEntry *e = k < 0 ? &season->entry[SEASON_PLAYER] : &season->entry[k];
            char num[64];
            int r;
            if (k >= 0 && !e->active) continue;
            if (k < 0) out_line(&o, "[PLAYER]");
            else out_line(&o, "[OPPONENT%2.2d]", k);
            out_line(&o, "Name=\"%s\"", e->name);
            out_line(&o, "VehFile=\"%s\"", e->veh_file);
            out_line(&o, "RCDFile=\"%s\"", e->rcd_file);
            for (r = 0; r < SEASON_RACES && e->finish_pos[r] >= 0; r++) {
                out_line(&o, "FinishPosition%2.2d=%d", r, e->finish_pos[r]);
                career_number(e->finish_pts[r], 0, num, sizeof(num));
                out_line(&o, "FinishPoints%2.2d=%s", r, num);
            }
            career_number(e->points, 0, num, sizeof(num));
            out_line(&o, "SeasonPoints=%s", num);
            out_line(&o, "PointsPosition=%d", e->points_pos);
            out_line(&o, "PolesTaken=%d", e->poles);
            out_line(&o, "OriginalGridPosition=%d", e->orig_grid);
            out_line(&o, "CurrentGridPosition=%d", e->cur_grid);
            out_line(&o, "ControlType=%d", e->control);
            out_line(&o, "Active=%d", e->active ? 1 : 0);
            out_line(&o, "");
        }
        out_line(&o, "");
    }
    /* [PLAYERTRACKSTAT] blocks, no empty line between them (sub_474F20). */
    for (i = 0; i < career->track_count; i++) {
        const CareerTrack *t = &career->tracks[i];
        int k;
        out_line(&o, "[PLAYERTRACKSTAT]");
        out_line(&o, "TrackName=%s", t->name);
        out_line(&o, "TrackFile=%s", t->file);
        for (k = 0; k < t->rec_count; k++) {
            out_line(&o, "ClassRecord=\"%s\",%d,%.4f,%.4f,%.4f", t->rec[k].cls, t->rec[k].laps, t->rec[k].best, t->rec[k].qual, t->rec[k].race);
        }
    }
    out_line(&o, "");
    ok = write_file(career->path, o.buf, o.n);
    free(o.buf);
    return ok;
}

void career_close(Career *career) {
    int i;
    free(career->head);
    for (i = 0; i < career->track_count; i++) free(career->tracks[i].rec);
    free(career->tracks);
    career->tracks = 0;
    career->track_count = career->track_cap = 0;
    for (i = 0; i < career->season_count; i++) season_free(&career->seasons[i]);
    free(career->seasons);
    career->seasons = 0;
    career->head = 0;
    career->season_count = career->season_cap = 0;
    free(career->vehicles);
    career->vehicles = 0;
    career->vehicle_count = career->vehicle_cap = 0;
}

int career_open(Career *career, const char *root, const char *player, const Rfm *rfm, const VehicleDeal *deals, int deal_count,
                const char *sp_filter, const char *mp_filter) {
    char dir[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    career_close(career);
    memset(career, 0, sizeof(*career));
    str_copy(career->game_root, sizeof(career->game_root), root);
    snprintf(dir, sizeof(dir), "%s/UserData/%s", plat_own_root(root), player);
    snprintf(career->path, sizeof(career->path), "%s/%s.cch", dir, rfm ? rfm->stem : "rFactor");
    if (read_file(career->path, &data, &size)) {
        char *text = xmalloc(size + 1);
        memcpy(text, data, size);
        text[size] = 0;
        free(data);
        parse_career(career, text);
        free(text);
        return 1;
    }
    /* A new career (sub_4738D0): the rFm's starting experience, money and vehicles, the header line of the game's
       text files, CurSeasIndex 0 as the game writes it without a season. */
    {
        const char *head = profile_header_line(root);
        size_t len = 0;
        if (head[0]) keep_line(&career->head, &len, head);
    }
    str_copy(career->sp_filter, sizeof(career->sp_filter), sp_filter ? sp_filter : "");
    str_copy(career->mp_filter, sizeof(career->mp_filter), mp_filter ? mp_filter : "");
    if (rfm) {
        career->money = rfm->starting_money;
        career->experience = rfm->starting_experience;
        grant_starting_vehicles(career, rfm, deals, deal_count);
    }
    /* The values of a new career's keys the player file does not give (copied from it at each save). */
    career->ai_realism = 0.5f;
    career->sp_ai_strength = career->mp_ai_strength = 95;
    make_dirs(dir);
    career_save(career);
    return 2;
}
int career_buy_vehicle(Career *career, const VehicleDeal *deal, char *msg, size_t cap) {
    OwnedVehicle *owned;
    if (career_owned(career, deal->path)) {
        str_copy(msg, cap, "You already own this vehicle");
        return 0;
    }
    if (career->experience < deal->unlock_experience) {
        str_copy(msg, cap, "Vehicle is locked");
        return 0;
    }
    if (career->money < deal->base_price) {
        str_copy(msg, cap, "Insufficient funds to purchase vehicle");
        return 0;
    }
    owned = add_owned(career, deal->path, deal->base_price, 0);
    if (!owned) {
        return 0;
    }
    career->money -= deal->base_price;
    career_save(career);
    msg[0] = 0;
    return 1;
}

int career_sell_vehicle(Career *career, const VehicleDeal *deal, const UpgradeSet *set, char *msg, size_t cap) {
    OwnedVehicle *owned = career_owned(career, deal->path);
    int index;
    if (!owned) {
        str_copy(msg, cap, "N/A");
        return 0;
    }
    career->money += career_selling_price(owned, deal->base_price, set);
    index = (int)(owned - career->vehicles);
    memmove(&career->vehicles[index], &career->vehicles[index + 1], (size_t)(career->vehicle_count - index - 1) * sizeof(OwnedVehicle));
    career->vehicle_count--;
    career_save(career);
    msg[0] = 0;
    return 1;
}

/* The credits with an amount added as the game adds it (sub_46EDE0): held at the int's bounds. */
static void money_add(Career *career, int delta) {
    long long v = (long long)career->money + delta;
    career->money = v > 2147483647LL ? 2147483647 : v < -2147483647LL - 1 ? (int)(-2147483647 - 1) : (int)v;
}

/* A level owned and installed (sub_586570): the type's record made when it has none, its level 0 owned from the start;
   the level's bit set, the installed level set to it. */
static int own_and_install(OwnedVehicle *owned, const char *type, int level) {
    OwnedUpgrade *up = owned_upgrade(owned, type, 0);
    if (!up) {
        up = owned_upgrade(owned, type, 1);
        if (!up) return 0;
        up->mask[0] = 1u;
    }
    if (level < 0 || level >= 64) return 0;
    up->mask[level >> 5] |= 1u << (level & 31);
    up->installed = level;
    return 1;
}

int career_upgrade_test(const Career *career, const VehicleDeal *deal, const UpgradeSet *set, int action, int type, int level, char *msg, size_t cap) {
    const OwnedVehicle *owned = deal ? career_owned((Career *)career, deal->path) : 0;
    const UpgradeType *t;
    if (msg && cap) msg[0] = 0;
    if (!set || type < 0 || type >= set->type_count) {
        if (msg) str_copy(msg, cap, "Non-existent upgrade type");
        return 0;
    }
    if (!owned) {
        /* The game's page tests only an owned car's buttons. */
        if (msg) str_copy(msg, cap, "You must own this vehicle");
        return 0;
    }
    t = &set->types[type];
    if (action == 0) {
        /* Buy (sub_46FA70). */
        int k;
        if (level < 0 || level >= t->level_count) {
            if (msg) str_copy(msg, cap, "Upgrade level doesn't exist");
            return 0;
        }
        for (k = 1; t->incremental && k < level; k++) {
            if (!career_level_owned(owned, t->name, k)) {
                if (msg) str_copy(msg, cap, "Must purchase each level of this upgrade type incrementally");
                return 0;
            }
        }
        if (career_level_owned(owned, t->name, level)) {
            if (msg) str_copy(msg, cap, "You already own this upgrade level");
            return 0;
        }
        if ((long long)career->money - t->levels[level].price < 0) {
            if (msg) str_copy(msg, cap, "Insufficient funds to purchase upgrade");
            return 0;
        }
        return 1;
    }
    if (!career_level_owned(owned, t->name, level) || level < 0 || level >= t->level_count) {
        if (msg) str_copy(msg, cap, "Upgrade level is not currently owned");
        return 0;
    }
    if (action == 1) {
        /* Sell (sub_46E880). */
        if (level == 0) {
            if (msg) str_copy(msg, cap, "Cannot sell base level");
            return 0;
        }
        if (!(t->resale > 0.0f)) {
            if (msg) str_copy(msg, cap, "Cannot be sold");
            return 0;
        }
        return 1;
    }
    /* Install (sub_46E910). */
    if (career_level_installed(owned, t->name) == level) {
        if (msg) str_copy(msg, cap, "Upgrade is already installed");
        return 0;
    }
    return 1;
}

/* The actions without their test nor the file's writing: buy (sub_46FBB0), sell (sub_46FC20), install (sub_46E9D0). */
static void do_buy(Career *career, OwnedVehicle *owned, const UpgradeType *t, int level) {
    int price = t->levels[level].price;
    /* MoneySpent up by the price, the credits down by it, the level owned and installed. */
    owned->money_spent += price;
    money_add(career, -price);
    own_and_install(owned, t->name, level);
}

static void do_sell(Career *career, OwnedVehicle *owned, const UpgradeType *t, int level) {
    OwnedUpgrade *up = owned_upgrade(owned, t->name, 0);
    int price = t->levels[level].price, j;
    if (!up) return;
    /* MoneySpent down by the price, the credits up by the price x ResaleValue (the game's conversion); the level no
       longer owned and the installed level the highest still owned (sub_585880), whichever was installed. */
    owned->money_spent -= price;
    money_add(career, round_money((float)price * t->resale));
    up->mask[level >> 5] &= ~(1u << (level & 31));
    up->installed = 0;
    for (j = 0; j < 64; j++) {
        if ((up->mask[j >> 5] >> (j & 31)) & 1u) up->installed = j;
    }
}

int career_buy_upgrade(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int type, int level, char *msg, size_t cap) {
    if (!career_upgrade_test(career, deal, set, 0, type, level, msg, cap)) return 0;
    do_buy(career, career_owned(career, deal->path), &set->types[type], level);
    career_save(career);
    return 1;
}

int career_sell_upgrade(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int type, int level, char *msg, size_t cap) {
    if (!career_upgrade_test(career, deal, set, 1, type, level, msg, cap)) return 0;
    do_sell(career, career_owned(career, deal->path), &set->types[type], level);
    career_save(career);
    return 1;
}

int career_install_upgrade(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int type, int level, char *msg, size_t cap) {
    if (!career_upgrade_test(career, deal, set, 2, type, level, msg, cap)) return 0;
    /* sub_46E9D0. */
    own_and_install(career_owned(career, deal->path), set->types[type].name, level);
    career_save(career);
    return 1;
}

int upgrades_class_level(const UpgradeSet *set, int cls, const char *type) {
    const UpgradeClass *c;
    int k;
    if (!set || cls < 0 || cls >= set->class_count) return 0;
    c = &set->classes[cls];
    for (k = 0; k < c->count; k++) {
        if (strcasecmp(c->types[k], type) == 0) return c->levels[k];
    }
    return 0;
}

void upgrades_code_pack(const UpgradeSet *set, const int *levels, unsigned char *code) {
    int t, bit = 0, b;
    memset(code, 0, UP_CODE_BYTES);
    for (t = 0; set && t < set->type_count; t++) {
        int nb = upfile_code_bits(set->types[t].level_count), v = levels ? levels[t] : 0;
        if (bit + nb > 8 * UP_CODE_BYTES) break;
        for (b = 0; b < nb; b++, bit++) code[bit / 8] |= (unsigned char)(((v >> b) & 1) << (bit % 8));
    }
}

int upgrades_net_levels(const UpgradeSet *set, const OwnedVehicle *owned, int fixed, int *levels, const char **package) {
    int t, cls = -1;
    if (package) *package = "";
    if (!set) return -1;
    for (t = 0; t < set->type_count; t++) {
        levels[t] = career_level_installed(owned, set->types[t].name);
        if (levels[t] == 0 && set->types[t].level_count >= 2 &&
            (strcasecmp(set->types[t].name, "Cockpit Driver Arms") == 0 || strcasecmp(set->types[t].name, "Driver Arms") == 0)) {
            const char *n0 = set->types[t].levels[0].name;
            const char *n1 = set->types[t].levels[1].name;
            if ((strcasecmp(n0, "Invisible") == 0 || strcasecmp(n0, "Off") == 0) &&
                (strcasecmp(n1, "Visible") == 0 || strcasecmp(n1, "On") == 0))
                levels[t] = 1;
        }
    }
    if (!fixed || !owned) return -1;
    {
        /* sub_52C6E0: the class the installed levels score (sub_585940), when it names one of the file's classes, gives
           every type its AIList level (a type it does not name: 0). */
        const char *name = upgrades_score_class(set, owned);
        for (t = 0; name[0] && t < set->class_count && cls < 0; t++) {
            if (strcasecmp(set->classes[t].name, name) == 0) cls = t;
        }
        if (cls < 0) return -1;
        for (t = 0; t < set->type_count; t++) levels[t] = upgrades_class_level(set, cls, set->types[t].name);
        if (package) *package = set->classes[cls].name;
    }
    return cls;
}

int career_package_price(const Career *career, const VehicleDeal *deal, const UpgradeSet *set, int cls) {
    const OwnedVehicle *owned = deal ? career_owned((Career *)career, deal->path) : 0;
    int t, i, sum = 0;
    if (!set || cls < 0 || cls >= set->class_count) return 0;
    /* sub_4E1420: for each type, its class level (an Incremental type's levels from 0 to it), the levels the owned car
       does not own, each its Price (a level the type does not have counts nothing). */
    for (t = 0; t < set->type_count; t++) {
        const UpgradeType *ty = &set->types[t];
        int lv = upgrades_class_level(set, cls, ty->name);
        for (i = ty->incremental ? 0 : lv; i <= lv; i++) {
            if (owned && career_level_owned(owned, ty->name, i)) continue;
            if (i >= 0 && i < ty->level_count) sum += ty->levels[i].price;
        }
    }
    return sum;
}

int career_package_test(const Career *career, const VehicleDeal *deal, const UpgradeSet *set, int action, int cls) {
    const OwnedVehicle *owned = deal ? career_owned((Career *)career, deal->path) : 0;
    long long money = career->money;
    int t, i, all = 1, any = 0;
    if (!owned || !set || cls < 0 || cls >= set->class_count) return 0;
    for (t = 0; t < set->type_count; t++) {
        const UpgradeType *ty = &set->types[t];
        int lv = upgrades_class_level(set, cls, ty->name);
        if (action == 0) {
            /* Buy (sub_46FC90): a type whose class level is not owned costs that level's Price, an Incremental type's
               the Prices of its levels from 0 to it (owned or not); the credits, less those costs type after type, never
               below 0. */
            if (career_level_owned(owned, ty->name, lv)) continue;
            all = 0;
            for (i = ty->incremental ? 0 : lv; i <= lv; i++) {
                if (i < 0 || i >= ty->level_count) continue;
                money -= ty->levels[i].price;
                if (money < 0) return 0;
            }
        } else if (action == 1) {
            /* Sell (sub_46FE10): some type's class level can be sold. */
            if (lv >= 0 && lv < ty->level_count && career_upgrade_test(career, deal, set, 1, t, lv, 0, 0)) any = 1;
        } else {
            /* Install (sub_46FEF0): every type owns its class level, some type has another installed. */
            if (!career_level_owned(owned, ty->name, lv)) return 0;
            if (career_level_installed(owned, ty->name) != lv) all = 0;
        }
    }
    if (action == 0) return !all;
    if (action == 1) return any;
    return !all;
}

int career_package_action(Career *career, const VehicleDeal *deal, const UpgradeSet *set, int action, int cls) {
    OwnedVehicle *owned;
    int t, i;
    if (!career_package_test(career, deal, set, action, cls)) return 0;
    owned = career_owned(career, deal->path);
    for (t = 0; t < set->type_count; t++) {
        const UpgradeType *ty = &set->types[t];
        int lv = upgrades_class_level(set, cls, ty->name);
        if (action == 0) {
            /* Each level from 0 (an Incremental type) or the class level up to it: bought when the game's test lets it,
               then installed when it may be (sub_46FBB0, sub_46E9D0). */
            for (i = ty->incremental ? 0 : lv; i <= lv; i++) {
                if (career_upgrade_test(career, deal, set, 0, t, i, 0, 0)) do_buy(career, owned, ty, i);
                if (career_upgrade_test(career, deal, set, 2, t, i, 0, 0)) own_and_install(owned, ty->name, i);
            }
        } else if (action == 1) {
            /* Each type's class level sold when it may be (sub_46FC20). */
            if (lv >= 0 && lv < ty->level_count && career_upgrade_test(career, deal, set, 1, t, lv, 0, 0)) do_sell(career, owned, ty, lv);
        } else {
            /* Each type's class level installed (sub_586570). */
            own_and_install(owned, ty->name, lv);
        }
    }
    career_save(career);
    return 1;
}
