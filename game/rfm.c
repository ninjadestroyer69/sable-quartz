/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rfm.h"

#include "common.h"
#include "fsutil.h"
#include "plat.h"

#include <strings.h>

#define FILTER_TERMS 48

static int split_terms(const char *text, const char *delims, char terms[][48], char *modes, int cap) {
    const char *p = text;
    int count = 0;
    char mode = '|';
    while (p && *p && count < cap) {
        size_t n = 0;
        while (*p && strchr(delims, *p)) {
            if (modes && (*p == '|' || *p == '&' || *p == '!')) {
                mode = *p;
            }
            p++;
        }
        if (!*p) {
            break;
        }
        while (p[n] && !strchr(delims, p[n])) {
            n++;
        }
        if (n >= 48) {
            n = 47;
        }
        if (modes && n == 3 && strncasecmp(p, "OR:", 3) == 0) {
            mode = '|';
        } else if (modes && n == 4 && strncasecmp(p, "AND:", 4) == 0) {
            mode = '&';
        } else if (modes && n == 4 && strncasecmp(p, "NOT:", 4) == 0) {
            mode = '!';
        } else {
            memcpy(terms[count], p, n);
            terms[count][n] = 0;
            if (modes) {
                modes[count] = mode;
            }
            count++;
        }
        while (p[n] && !strchr(delims, p[n])) {
            n++;
        }
        p += n;
    }
    return count;
}

static int has_term(char props[][48], int prop_count, const char *term) {
    int i;
    for (i = 0; i < prop_count; i++) {
        if (strcasecmp(props[i], term) == 0 || strcmp(term, "*") == 0) {
            return 1;
        }
    }
    return 0;
}

int rfm_filter_match(const char *filter, const char *properties) {
    static char terms[FILTER_TERMS][48];
    static char props[FILTER_TERMS][48];
    char modes[FILTER_TERMS];
    int term_count = split_terms(filter, " ,\t|&!", terms, modes, FILTER_TERMS);
    int prop_count = split_terms(properties, " ,\t", props, 0, FILTER_TERMS);
    int and_count = 0;
    int matched = 0;
    int i;
    for (i = 0; i < term_count; i++) {
        if (modes[i] == '|' && has_term(props, prop_count, terms[i])) {
            matched = 1;
        }
        if (modes[i] == '&') {
            and_count++;
        }
    }
    if (!matched) {
        if (and_count == 0) {
            return 0;
        }
        for (i = 0; i < term_count; i++) {
            if (modes[i] == '&' && !has_term(props, prop_count, terms[i])) {
                return 0;
            }
        }
        matched = 1;
    }
    for (i = 0; i < term_count; i++) {
        if (modes[i] == '!' && has_term(props, prop_count, terms[i])) {
            return 0;
        }
    }
    return matched;
}

int rfm_filter_terms(const char *filter, char terms[][48], int cap) {
    static char all[FILTER_TERMS][48];
    char modes[FILTER_TERMS];
    int n, i, o = 0;
    if (!terms || cap < 1) {
        return 0;
    }
    n = split_terms(filter, " ,\t|&!", all, modes, FILTER_TERMS);
    for (i = 0; i < n && o < cap; i++) {
        if (modes[i] == '!' || !all[i][0] || strcmp(all[i], "*") == 0) {
            continue;
        }
        memcpy(terms[o], all[i], 48);
        o++;
    }
    return o;
}

static char *read_all(const char *path) {
    int fd = plat_open(path, PLAT_O_READ);
    int64_t size;
    char *data;
    if (fd < 0) {
        return 0;
    }
    size = plat_seek(fd, 0, PLAT_SEEK_END);
    plat_seek(fd, 0, PLAT_SEEK_SET);
    if (size <= 0 || size > 512 * 1024) {
        plat_close(fd);
        return 0;
    }
    data = malloc((size_t)size + 1);
    if (!data) {
        plat_close(fd);
        return 0;
    }
    if (plat_read(fd, data, (size_t)size) != size) {
        free(data);
        plat_close(fd);
        return 0;
    }
    data[size] = 0;
    plat_close(fd);
    return data;
}

static void strip_comment(char *line) {
    char *c = strstr(line, "//");
    if (c) {
        *c = 0;
    }
}

static void copy_trimmed(char *dst, size_t cap, const char *src) {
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

static int key_is(const char *key, const char *want) {
    return strcasecmp(key, want) == 0;
}

/* ConfigOverrides keys the game applies (sub_4654D0 as a landmark); GamesDir, the commentary and video keys are
   ignored. The last two are file names, the others folders. */
static const char *const k_config_keys[RFM_CONFIG_KEYS] = {
    "SoundDir", "VehicleSound", "OptionsAnim", "OptionsFlags", "OptionsSounds", "OSCFile", "OptionsDir", "MovieDir",
    "TracksDir", "PitsDir", "VehiclesDir", "DriversDir", "HelmetsDir", "MusicDir", "ReplayDir", "ReplayPluginsDir",
    "PluginsDir", "LogDir", "SaveDir", "CameraEditorResourceDir", "ShadersDir", "ControllerDir", "ScreenShotsDir",
    "SupportDir", "LanguagesDir", "LanguagesFile",
};

static void config_override(Rfm *rfm, const char *key, const char *value) {
    int i, j;
    for (i = 0; i < RFM_CONFIG_KEYS; i++) {
        if (!key_is(key, k_config_keys[i])) continue;
        for (j = 0; j < rfm->config_count; j++) {
            if (key_is(rfm->config_key[j], key)) return; /* the first line wins */
        }
        if (rfm->config_count >= RFM_CONFIG_KEYS) return;
        str_copy(rfm->config_key[rfm->config_count], sizeof(rfm->config_key[0]), k_config_keys[i]);
        str_copy(rfm->config_val[rfm->config_count], sizeof(rfm->config_val[0]), value);
        if (!key_is(key, "OSCFile") && !key_is(key, "LanguagesFile")) {
            char *v = rfm->config_val[rfm->config_count];
            size_t n = strlen(v);
            if (n > 0 && v[n - 1] != '\\' && v[n - 1] != '/' && n + 1 < sizeof(rfm->config_val[0])) strcat(v, "\\");
        }
        if (key_is(key, "VehiclesDir")) str_copy(rfm->vehicles_dir, sizeof(rfm->vehicles_dir), rfm->config_val[rfm->config_count]);
        rfm->config_count++;
        return;
    }
}

static const char *const k_ses_names[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};

/* The session of a <Session>Start key, -1 for any other key. */
static int ses_start_key(const char *key) {
    int s;
    for (s = 0; s < 8; s++) {
        char k2[24];
        snprintf(k2, sizeof(k2), "%sStart", k_ses_names[s]);
        if (key_is(key, k2)) return s;
    }
    return -1;
}

/* A rule's value as the game reads it: a number, or true / yes (1), false / no (0); 0 when it is neither. */
static int rule_value(const char *value, float *out) {
    char *end;
    float f = strtof(value, &end);
    if (end != value) {
        *out = f;
        return 1;
    }
    if (key_is(value, "true") || key_is(value, "yes")) {
        *out = 1.0f;
        return 1;
    }
    if (key_is(value, "false") || key_is(value, "no")) {
        *out = 0;
        return 1;
    }
    return 0;
}

static void parse_rfm(Rfm *rfm, char *text) {
    char block[8][32];
    int depth = 0;
    char pending[32] = "";
    RfmSeason *season = 0;
    char *line = text;
    while (line && *line) {
        char *next = strchr(line, '\n');
        char *trim;
        char *eq;
        if (next) {
            *next++ = 0;
        }
        strip_comment(line);
        trim = str_trim(line);
        if (!trim[0]) {
            line = next;
            continue;
        }
        if (trim[0] == '{') {
            if (depth < 8) {
                str_copy(block[depth], sizeof(block[depth]), pending);
            }
            depth++;
            pending[0] = 0;
            line = next;
            continue;
        }
        if (trim[0] == '}') {
            if (depth > 0) {
                depth--;
                if (depth < 8 && key_is(block[depth], "Season")) {
                    season = 0;
                }
            }
            line = next;
            continue;
        }
        eq = strchr(trim, '=');
        if (!eq) {
            const char *top = depth > 0 && depth <= 8 ? block[depth - 1] : "";
            if (key_is(top, "SceneOrder")) {
                if (season && depth >= 2 && season->scene_count < RFM_SCENES) {
                    copy_trimmed(season->scenes[season->scene_count++], 48, trim);
                } else if (!season && rfm->scene_count < RFM_SCENES) {
                    copy_trimmed(rfm->scenes[rfm->scene_count++], 48, trim);
                }
            } else {
                str_copy(pending, sizeof(pending), trim);
            }
            line = next;
            continue;
        }
        *eq = 0;
        {
            char key[64];
            char value[192];
            copy_trimmed(key, sizeof(key), trim);
            copy_trimmed(value, sizeof(value), eq + 1);
            if (depth == 1 && !season && key_is(block[0], "ConfigOverrides")) {
                config_override(rfm, key, value);
            } else if (depth == 1 && !season && key_is(block[0], "DefaultScoring")) {
                /* Rules of the series: every numeric (or true / false) value kept by name; the start keys also fill
                   their fields. */
                float f;
                if (rule_value(value, &f) && rfm->score_count < RFM_SCORE_KEYS) {
                    str_copy(rfm->score_key[rfm->score_count], sizeof(rfm->score_key[0]), key);
                    rfm->score_val[rfm->score_count++] = f;
                }
                {
                    static const char *const ses[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};
                    int s;
                    for (s = 0; s < 8; s++) {
                        char k2[24];
                        snprintf(k2, sizeof(k2), "%sDay", ses[s]);
                        if (key_is(key, k2)) str_copy(rfm->ses_day[s], sizeof(rfm->ses_day[s]), value);
                        snprintf(k2, sizeof(k2), "%sStart", ses[s]);
                        if (key_is(key, k2)) str_copy(rfm->ses_start[s], sizeof(rfm->ses_start[s]), value);
                    }
                }
                if (key_is(key, "RacePitKPH")) rfm->race_pit_kph = (float)atof(value);
                else if (key_is(key, "NormalPitKPH")) rfm->normal_pit_kph = (float)atof(value);
                else if (key_is(key, "FormationSpeedKPH")) rfm->formation_kph = (float)atof(value);
                else if (key_is(key, "RollingStartLoc")) rfm->rolling_loc = atoi(value);
                else if (key_is(key, "FormationAndStart")) {
                    rfm->formation_set = 1;
                    rfm->formation_and_start = atoi(value);
                }
            } else if (depth == 1 && !season && key_is(block[0], "Drafting")) {
                /* The series' wake (spec_annexes_physique 4.2), which an HDV's [BODYAERO] keys override. */
                static const char *const keys[RFM_DRAFT_KEYS] = {"BaseDropoff", "LeadingExponent", "FollowingExponent", "VehicleWidth",
                                                                 "SideEffect", "SideLeadingExponent", "SideFollowingExponent"};
                int k;
                for (k = 0; k < RFM_DRAFT_KEYS; k++) {
                    char *end;
                    float f = strtof(value, &end);
                    if (key_is(key, keys[k]) && end != value) {
                        rfm->draft[k] = f;
                        rfm->draft_mask |= 1u << k;
                    }
                }
            } else if (depth == 1 && !season && key_is(block[0], "PitGroupOrder") && key_is(key, "PitGroup")) {
                /* "PitGroup = <vehicles sharing the pit>, <group name>" (sub_483220 as a landmark,
                   spec_nombre_adversaires 3.3): the game keeps 52 groups at most ("Cannot handle number of teams"),
                   a number from 1 to 3 ("Number sharing pit out of range") and a name after the comma ("must be in
                   format"); any other line is left out, and the pits of the groups after it move up. */
                char *comma = strchr(value, ',');
                long share = atol(value);
                const char *name = comma ? comma + 1 : "";
                while (*name == ' ' || *name == '	') name++;
                if (rfm->pit_group_count < RFM_PIT_GROUPS && share >= 1 && share <= 3 && *name) {
                    int i = rfm->pit_group_count++;
                    rfm->pit_share[i] = (unsigned char)share;
                    copy_trimmed(rfm->pit_groups[i], sizeof(rfm->pit_groups[i]), name);
                }
            } else if (depth == 0) {
                float rv;
                int ss = ses_start_key(key);
                if (ss >= 0) str_copy(rfm->root_ses_start[ss], sizeof(rfm->root_ses_start[ss]), value);
                else if (!key_is(key, "Season") && rfm->root_count < RFM_ROOT_KEYS && rule_value(value, &rv)) {
                    str_copy(rfm->root_key[rfm->root_count], sizeof(rfm->root_key[0]), key);
                    rfm->root_val[rfm->root_count++] = rv;
                }
                if (key_is(key, "Season")) {
                    if (rfm->season_count < RFM_SEASONS) {
                        season = &rfm->seasons[rfm->season_count++];
                        memset(season, 0, sizeof(*season));
                        str_copy(season->name, sizeof(season->name), value);
                        str_copy(season->full_name, sizeof(season->full_name), value);
                    }
                    str_copy(pending, sizeof(pending), "Season");
                } else if (key_is(key, "Mod Name")) {
                    str_copy(rfm->name, sizeof(rfm->name), value);
                    rfm->has_mod_name = 1;
                } else if (key_is(key, "Game Name")) {
                    str_copy(rfm->game_name, sizeof(rfm->game_name), value);
                    rfm->has_game_name = 1;
                } else if (key_is(key, "Vehicle Filter")) {
                    str_copy(rfm->vehicle_filter, sizeof(rfm->vehicle_filter), value);
                } else if (key_is(key, "Track Filter")) {
                    str_copy(rfm->track_filter, sizeof(rfm->track_filter), value);
                } else if (key_is(key, "SafetyCar")) {
                    str_copy(rfm->safety_car, sizeof(rfm->safety_car), value);
                } else if (key_is(key, "Max Opponents")) {
                    rfm->max_opponents = atoi(value);
                    rfm->has_max_opponents = 1;
                } else if (key_is(key, "Min Championship Opponents")) {
                    rfm->min_championship_opponents = atoi(value);
                    rfm->has_min_championship_opponents = 1;
                } else if (key_is(key, "Loading Bar Color")) {
                    /* The loading screen's bar (sub_48FC10 reads it with atol; spec_affichage_restes 1.1). */
                    if (!rfm->has_loading_bar_color) rfm->loading_bar_color = atol(value);
                    rfm->has_loading_bar_color = 1;
                } else if (key_is(key, "StartingMoney")) {
                    rfm->starting_money = atoi(value);
                } else if (key_is(key, "StartingExperience")) {
                    rfm->starting_experience = atoi(value);
                } else if (key_is(key, "StartingVehicle") && rfm->starting_vehicle_count < RFM_START_VEHICLES) {
                    str_copy(rfm->starting_vehicles[rfm->starting_vehicle_count++], 96, value);
                } else if (key_is(key, "DriveAnyUnlocked")) {
                    /* sub_4738D0 as a landmark: "no", "false", "0" -> 0 (own to drive); "all" or "2" -> 2 (drive
                       anything); any other value -> 1 (unlocked to drive), as a missing key. */
                    if (key_is(value, "no") || key_is(value, "false") || str_eq(value, "0")) rfm->drive_any_unlocked = 0;
                    else if (str_eq(value, "2") || key_is(value, "all")) rfm->drive_any_unlocked = 2;
                    else rfm->drive_any_unlocked = 1;
                } else if (key_is(key, "Practice1Duration") || key_is(key, "Practice2Duration") ||
                           key_is(key, "Practice3Duration") || key_is(key, "Practice4Duration")) {
                    rfm->session_minutes[key[8] - '1'] = (float)atof(value);
                } else if (key_is(key, "QualifyDuration")) {
                    rfm->session_minutes[4] = (float)atof(value);
                } else if (key_is(key, "WarmupDuration")) {
                    rfm->session_minutes[5] = (float)atof(value);
                } else if (key_is(key, "QualifyLaps")) {
                    rfm->qualify_laps = atoi(value);
                } else if (key_is(key, "RaceLaps")) {
                    rfm->race_laps = atoi(value);
                } else if (key_is(key, "RaceTime")) {
                    rfm->race_minutes = (float)atof(value);
                } else if (key_is(key, "RacePitKPH")) {
                    rfm->race_pit_kph = (float)atof(value);
                } else if (key_is(key, "FormationAndStart")) {
                    rfm->formation_set = 1;
                    rfm->formation_and_start = atoi(value);
                } else if (key_is(key, "FormationSpeedKPH")) {
                    rfm->formation_kph = (float)atof(value);
                } else if (key_is(key, "RollingStartLoc")) {
                    rfm->rolling_loc = atoi(value);
                } else if (key_is(key, "NormalPitKPH")) {
                    rfm->normal_pit_kph = (float)atof(value);
                } else if (key_is(key, "PitOrderByQualifying")) {
                    rfm->pit_by_qualifying = atoi(value) != 0 || strcasecmp(value, "true") == 0;
                }
            } else if (season && depth == 1) {
                float rv;
                int ss = ses_start_key(key);
                if (ss >= 0) str_copy(season->ses_start[ss], sizeof(season->ses_start[ss]), value);
                else if (rfm->season_key_count < RFM_SEASON_KEYS && rule_value(value, &rv)) {
                    int k = rfm->season_key_count++;
                    str_copy(rfm->season_key[k], sizeof(rfm->season_key[0]), key);
                    rfm->season_val[k] = rv;
                    rfm->season_of[k] = (unsigned char)(season - rfm->seasons);
                }
                if (key_is(key, "FullSeasonName")) {
                    str_copy(season->full_name, sizeof(season->full_name), value);
                } else if (key_is(key, "Vehicle Filter")) {
                    str_copy(season->vehicle_filter, sizeof(season->vehicle_filter), value);
                } else if (key_is(key, "Min Championship Opponents")) {
                    season->min_opponents = atoi(value);
                    season->has_min_opponents = 1;
                } else if (key_is(key, "Max Opponents")) {
                    season->max_opponents = atoi(value);
                    season->has_max_opponents = 1;
                } else if (key_is(key, "MinExperience")) {
                    season->min_experience = atoi(value);
                } else if (key_is(key, "EntryFee")) {
                    season->entry_fee = atoi(value);
                }
            }
        }
        line = next;
    }
}

int rfm_max_opponents(const Rfm *rfm, const RfmSeason *season) {
    if (season && season->has_max_opponents) return season->max_opponents;
    return rfm && rfm->has_max_opponents ? rfm->max_opponents : 19;
}

int rfm_min_champ_opponents(const Rfm *rfm, const RfmSeason *season) {
    if (season && season->has_min_opponents) return season->min_opponents;
    return rfm && rfm->has_min_championship_opponents ? rfm->min_championship_opponents : 2;
}

static const Rfm *g_current;

void rfm_set_current(const Rfm *rfm) {
    g_current = rfm;
}

const Rfm *rfm_current(void) {
    return g_current;
}

int rfm_config_value(const char *root, const char *key, const char *fallback, char *out, size_t cap) {
    int i;
    if (g_current) {
        for (i = 0; i < g_current->config_count; i++) {
            if (key_is(g_current->config_key[i], key)) {
                str_copy(out, cap, g_current->config_val[i]);
                return 1;
            }
        }
    }
    return rfm_config_ini_value(root, key, fallback, out, cap);
}

int rfm_config_ini_value(const char *root, const char *key, const char *fallback, char *out, size_t cap) {
    char path[PATH_CAP];
    char *text;
    int found = 0;
    str_copy(out, cap, fallback ? fallback : "");
    if (!root || !find_ci(root, "Config.ini", path, sizeof(path))) return 0;
    text = read_all(path);
    if (!text) return 0;
    {
        char *line = text;
        while (line && *line && !found) {
            char *next = strchr(line, '\n');
            char *eq;
            if (next) *next++ = 0;
            strip_comment(line);
            eq = strchr(line, '=');
            if (eq) {
                char k[64];
                *eq = 0;
                copy_trimmed(k, sizeof(k), line);
                if (key_is(k, key)) {
                    copy_trimmed(out, cap, eq + 1);
                    found = 1;
                }
            }
            line = next;
        }
    }
    free(text);
    return found;
}

float rfm_scoring(const Rfm *rfm, const char *key, float fallback) {
    int i;
    if (!rfm || !key) return fallback;
    for (i = 0; i < rfm->score_count; i++) {
        if (strcasecmp(rfm->score_key[i], key) == 0) return rfm->score_val[i];
    }
    return fallback;
}

float rfm_rule(const Rfm *rfm, const char *season, const char *key, float fallback, int no_default) {
    int i, s = -1;
    if (!rfm || !key) return fallback;
    if (season && season[0]) {
        for (i = 0; i < rfm->season_count && s < 0; i++)
            if (key_is(rfm->seasons[i].name, season)) s = i;
    }
    if (s >= 0) {
        for (i = 0; i < rfm->season_key_count; i++)
            if (rfm->season_of[i] == s && key_is(rfm->season_key[i], key)) return rfm->season_val[i];
    }
    if (!no_default) {
        for (i = 0; i < rfm->score_count; i++)
            if (key_is(rfm->score_key[i], key)) return rfm->score_val[i];
    }
    for (i = 0; i < rfm->root_count; i++)
        if (key_is(rfm->root_key[i], key)) return rfm->root_val[i];
    return fallback;
}

int rfm_session_start(const Rfm *rfm, const char *season, int kind, char *out, size_t cap) {
    int i;
    if (!rfm || kind < 0 || kind > 7) return 0;
    if (season && season[0]) {
        for (i = 0; i < rfm->season_count; i++) {
            if (key_is(rfm->seasons[i].name, season) && rfm->seasons[i].ses_start[kind][0]) {
                str_copy(out, cap, rfm->seasons[i].ses_start[kind]);
                return 1;
            }
        }
    }
    if (rfm->ses_start[kind][0]) {
        str_copy(out, cap, rfm->ses_start[kind]);
        return 1;
    }
    if (rfm->root_ses_start[kind][0]) {
        str_copy(out, cap, rfm->root_ses_start[kind]);
        return 1;
    }
    return 0;
}

static void scan_dir(const char *dir, RfmList *list, int depth) {
    int fd;
    PlatDirEntry ent;
    if (depth > 4) return;
    fd = plat_dir_open(dir);
    if (fd < 0) return;
    memset(&ent, 0, sizeof(ent));
    while (plat_dir_read(fd, &ent) > 0 && list->count < RFM_MAX) {
        size_t n = strlen(ent.name);
        char path[PATH_CAP];
        if (ent.name[0] == '.' || strlen(dir) + n + 2 > sizeof(path)) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, ent.name);
        if (ent.st.is_dir) {
            scan_dir(path, list, depth + 1);
        } else if (n > 4 && strcasecmp(ent.name + n - 4, ".rfm") == 0) {
            char *text = read_all(path);
            Rfm *rfm = &list->items[list->count];
            if (text) {
                memset(rfm, 0, sizeof(*rfm));
                str_copy(rfm->path, sizeof(rfm->path), path);
                str_copy(rfm->file, sizeof(rfm->file), ent.name);
                str_copy(rfm->stem, sizeof(rfm->stem), ent.name);
                rfm->stem[n - 4] = 0;
                rfm->drive_any_unlocked = 1; /* a missing key */
                parse_rfm(rfm, text);
                if (!rfm->name[0]) {
                    str_copy(rfm->name, sizeof(rfm->name), rfm->stem);
                }
                free(text);
                list->count++;
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    plat_dir_close(fd);
}

static int cmp_rfm(const void *a, const void *b) {
    return strcasecmp(((const Rfm *)a)->file, ((const Rfm *)b)->file);
}

/* The traces of the scan (the game writes them in its trace file; the port in log.txt, rfm_scan_notes). */
static char g_notes[1024];

static void note(const char *fmt, const char *a, const char *b) {
    char line[320];
    size_t n = strlen(g_notes), k;
    snprintf(line, sizeof(line), fmt, a, b);
    k = strlen(line);
    /* Once each: the port reads the files for every mod at once, the game for the mod it loads. */
    {
        const char *p = g_notes;
        while ((p = strstr(p, line)) != 0) {
            if ((p == g_notes || p[-1] == '\n') && (p[k] == 0 || p[k] == '\n')) return;
            p += k;
        }
    }
    if (n + k + 2 >= sizeof(g_notes)) return;
    if (n) g_notes[n++] = '\n';
    memcpy(g_notes + n, line, k + 1);
}

const char *rfm_scan_notes(void) {
    return g_notes;
}

/* An additional season (sub_464F90, spec_petits_systemes 4): a file *.aos of GamesDir whose root has only the keys RFM
   and SEASON. It is for this mod when an RFM value equals, without case, the mod's Mod Name (63 characters at most;
   the file name without its extension without one); it is refused with a second SEASON ("There can be only one season
   per AOS file"), a season of the mod of the same name ("Trying to add season %s but it already exists") or any
   other key. Taken, the file is read into the mod as its rFm is: its SEASON block is one more season, after the
   others (the game adds SeasonSum, the file's sum, for the network only). */
static int aos_for(const Rfm *rfm, const char *src) {
    char *text = malloc(strlen(src) + 1), *line, *next;
    char season[64] = "", mod[64];
    int depth = 0, matched = 0, ok = 1, i;
    if (!text) return 0;
    strcpy(text, src);
    str_copy(mod, sizeof(mod), rfm->name);
    for (line = text; ok && line && *line; line = next) {
        char *trim, *eq;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        strip_comment(line);
        trim = str_trim(line);
        if (!trim[0]) continue;
        if (trim[0] == '{') {
            depth++;
            continue;
        }
        if (trim[0] == '}') {
            if (depth > 0) depth--;
            continue;
        }
        if (depth) continue;
        eq = strchr(trim, '=');
        {
            char key[64], value[192];
            if (eq) *eq = 0;
            copy_trimmed(key, sizeof(key), trim);
            copy_trimmed(value, sizeof(value), eq ? eq + 1 : "");
            if (key_is(key, "RFM")) {
                if (key_is(value, mod)) matched = 1;
            } else if (key_is(key, "SEASON")) {
                if (season[0]) {
                    note("There can be only one season per AOS file (%s and %s found ...)", season, value);
                    ok = 0;
                    break;
                }
                for (i = 0; i < rfm->season_count; i++) {
                    if (key_is(rfm->seasons[i].name, value)) break;
                }
                if (i < rfm->season_count) {
                    note("Trying to add season %s but it already exists%s", value, "");
                    ok = 0;
                    break;
                }
                str_copy(season, sizeof(season), value);
            } else {
                ok = 0;
            }
        }
    }
    free(text);
    return ok && matched;
}

static int cmp_name(const void *a, const void *b) {
    return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

static void add_seasons(const char *dir, RfmList *list) {
    char *names[64];
    int fd, n = 0, i, k;
    PlatDirEntry ent;
    fd = plat_dir_open(dir);
    if (fd < 0) return;
    memset(&ent, 0, sizeof(ent));
    while (plat_dir_read(fd, &ent) > 0 && n < 64) {
        size_t len = strlen(ent.name);
        if (!ent.st.is_dir && len > 4 && strcasecmp(ent.name + len - 4, ".aos") == 0) {
            names[n] = malloc(len + 1);
            if (names[n]) strcpy(names[n++], ent.name);
        }
        memset(&ent, 0, sizeof(ent));
    }
    plat_dir_close(fd);
    if (n > 1) qsort(names, (size_t)n, sizeof(names[0]), cmp_name);
    for (i = 0; i < n; i++) {
        char path[PATH_CAP], *text;
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        text = read_all(path);
        for (k = 0; text && k < list->count; k++) {
            Rfm *rfm = &list->items[k];
            int before = rfm->season_count;
            if (!aos_for(rfm, text)) continue;
            {
                char *copy = malloc(strlen(text) + 1);
                if (!copy) continue;
                strcpy(copy, text);
                parse_rfm(rfm, copy);
                free(copy);
            }
            if (rfm->season_count > before) note("%s: season from %s", rfm->file, names[i]);
        }
        free(text);
        free(names[i]);
    }
}

int rfm_games_dir(const char *install_root, char *out, size_t cap) {
    char rel[128];
    size_t n;
    rfm_config_value(install_root, "GamesDir", "rFm\\", rel, sizeof(rel));
    n = strlen(rel);
    while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
    if (!rel[0] || !resolve_from(install_root, rel, out, cap)) {
        snprintf(out, cap, "%s/rFm", install_root);
        return 0;
    }
    return 1;
}

/* Every *.RFM of GamesDir (Config.ini; ConfigOverrides cannot move it), at any depth (sub_479C60), in the order of the
   game's finder on NTFS: by name without case. */
int rfm_scan(const char *install_root, RfmList *list) {
    char dir[PATH_CAP];
    const Rfm *was = g_current;
    memset(list, 0, sizeof(*list));
    g_current = 0;
    rfm_games_dir(install_root, dir, sizeof(dir));
    g_current = was;
    g_notes[0] = 0;
    scan_dir(dir, list, 0);
    if (list->count > 1) qsort(list->items, (size_t)list->count, sizeof(Rfm), cmp_rfm);
    /* The additional seasons of GamesDir (sub_464F90, called by the rFm's loader sub_4654D0). */
    add_seasons(dir, list);
    {
        /* The network's limits (sub_4654D0): traces only, the mod and its seasons stay as they are. */
        int i, s;
        for (i = 0; i < list->count; i++) {
            const Rfm *rfm = &list->items[i];
            if (strlen(rfm->stem) > 19)
                note("RFM filename \"%s\" too long for multiplayer transfer, allowed 19 characters excluding path and extension%s",
                     rfm->file, "");
            for (s = 0; s < rfm->season_count; s++) {
                if (strlen(rfm->seasons[s].name) > 19)
                    note("Season name \"%s\" for RFM \"%s\" too long for multiplayer transfer, allowed 19 characters excluding path and "
                         "extension",
                         rfm->seasons[s].name, rfm->file);
            }
        }
    }
    return list->count;
}

int rfm_find(const RfmList *list, const char *file) {
    int i;
    for (i = 0; i < list->count; i++) {
        if (strcasecmp(list->items[i].file, file) == 0) {
            return i;
        }
    }
    return -1;
}
