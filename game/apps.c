/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "apps.h"

#include "ai.h"
#include "net.h"
#include "opponents.h"
#include "season.h"
#include "sndfmt.h"
#include "career.h"
#include "content.h"
#include "controls.h"
#include "display.h"
#include "ffb.h"
#include "credits.h"
#include "fsutil.h"
#include "gamerand.h"
#include "garage.h"
#include "glview.h"
#include "lang.h"
#include "modfs.h"
#include "menumouse.h"
#include "nethash.h"
#include "movie.h"
#include "particles.h"
#include "physics.h"
#include "profile.h"
#include "race.h"
#include "replay.h"
#include "results.h"
#include "rfm.h"
#include "settings.h"
#include "shaders.h"
#include "sound.h"
#include "spin.h"
#include "srvcopy.h"
#include "studio.h"
#include "textinput.h"
#include "plat.h"
#include "port.h"
#include "porttext.h"
#include "ui.h"
#include "vehrefs.h"
#include "weather_fx.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>

#define TEMPLATES 8
#define TREE_INDENT 12

typedef enum ListKind {
    LIST_NONE,
    LIST_SERIES,
    LIST_VEHICLE_TREE,
    LIST_VEHICLE_FILES,
    LIST_VEHICLES,
    LIST_TEAMS,
    LIST_UPGRADES,
    LIST_TRACKS,
    LIST_TRACK_TREE,
    LIST_SKINS,
    LIST_SEASONS,
    LIST_OPP_FILTER,
    LIST_OPP_CARS,
    LIST_RACEGRID,
    LIST_SEASON_VEHICLES,
    LIST_HELMETS,
    LIST_NATIONS,
    LIST_DESC_RFM,
    LIST_DESC_VEHICLE,
    LIST_DESC_TRACK,
    LIST_DESC_UPGRADE,
    LIST_DESC_SKIN,
    LIST_TRACKSTATS,
    LIST_DRIVER_STATS,
    LIST_STANDINGS,
    LIST_CONTROLS,
    LIST_REPLAY_FILES,
    LIST_DESC_REPLAY,
    LIST_SETUP_FOLDERS,
    LIST_SETUP_FILES,
    LIST_CHAT,
    LIST_MP_GAMES,
    LIST_MP_BOOKMARKS,
    LIST_QUAL_LEFT,
    LIST_QUAL_RIGHT,
    LIST_KINDS,
} ListKind;

enum { ROW_PLAIN, ROW_LEAF, ROW_FOLDER };

/* A row of the list being built; its text is in g_row_chars (ROW_TEXT), which is refilled with the rows. */
typedef struct Row {
    int text_at;
    short depth;
    char type;
    char open;
    char owned;
    char selected;
    char icon;     /* the monitor's grey row icon (FTIM14GreyOutlined.bmp): a car retired or disqualified */
    int id;
    unsigned color; /* its own colour (the chat box's lines), 0 the font's */
} Row;

typedef struct ListGeom {
    int tx, ty, tw, th;
    int bx, by, bw, bh;
    int ux, uy, uw, uh;
    int dx, dy, dw, dh;
    int row_h;
    int tree;
    int thumb;
    int has_bar;
    int g_y, g_h; /* the widget's top and height (a select box's thumb stays within them) */
} ListGeom;

typedef struct Template {
    char name[32];
    char *text;
} Template;

static const Menu *g_menu;
static char g_root[PATH_CAP];
static char g_ui_dir[PATH_CAP];
/* The current profile's name ("" before the first profile is made). */
static char g_player[48];
static Catalog *g_cat;
static RfmList g_rfms;
static int g_rfm = -1;
/* The rFm season picked in the season list (-1: none), and the owned vehicle (its career ID) CONTINUE kept for the
   season about to be created (-1). */
static int g_season = -1;
static int g_season_vehicle = -1;
static Career g_career;
/* Bumped at each change of the career (purchase, sale, season, filter, another rFm or profile): the lists computed from
   it (season states, owned vehicles found in the catalogue, the season's vehicles, statistics) are made again. */
static unsigned g_career_gen = 1;
static UpgradeSet g_upgrades;
static char g_upgrades_for[PATH_CAP];
static int g_up_type = -1;
static int g_up_level = -1;
static unsigned char g_up_open[UPG_TYPES];
/* The tree's "CLASS PACKAGES" (spec_physique_inventaire 3.4): g_up_type UP_PKG picks class g_up_level; its folder's row
   id UP_ROW_PKG, a class's UP_ROW_PKG + 1 + its index. */
#define UP_PKG (-2)
#define UP_ROW_PKG (UPG_TYPES * UPG_LEVELS)
static unsigned char g_up_pkg_open;
/* The levels the showroom's car is shown with on the upgrades page (the game's list at unk_B1DB5C): the car's installed
   levels (none for a car not owned) when the page comes or the car changes (sub_4E86D0), a picked level's type set to it,
   a picked class's types to its levels (sub_4E1420); the tree marks those levels with " *" (near 0x4D3D80). */
static int g_up_prev[UPG_TYPES];
static char g_up_prev_car[PATH_CAP];
/* Open flags of the vehicle and track tree folders, one per catalog row (as many as the catalog has). */
static unsigned char *g_tree_open_flags, *g_track_open_flags;
static int g_tree_open_n, g_track_open_n;
static int g_game_mode;
static VehicleDeal *g_deals;
static int g_deal_count;
static char g_msg[192];
static char g_status[96];
static Template g_templates[TEMPLATES];
static int g_template_count;
static Row *g_rows;
static int g_row_count, g_row_cap;
static char *g_row_chars;
static size_t g_row_used, g_row_chars_cap;
#define ROW_TEXT(row) (g_row_chars + (row)->text_at)
static int g_scroll[LIST_KINDS];
/* The game's scroll boxes (the vehicle and upgrade trees, under the game's mouse): units of the menus' space past the
   first line shown (box_pos). */
static int g_scroll_u[LIST_KINDS];
static int g_control_pick = -1;
/* POPUP_CONTROL_SET is open over the controls page while the controls wait for an input. */
static int g_control_popup;
/* 1 while the d-pad moves a list's selection (apps_move): the controls list then only selects its row. */
static int g_list_moving;
static int g_drag_scroll;
static int g_drag_y;
/* Where the finger went down on a list (apps_drag): 0 its lines (they follow the finger), 1 its bar (the bar follows the
   finger, as a tap there), 2 an arrow of its bar (nothing more than the tap's line). */
static int g_drag_bar;
static char g_pressed_kind[MENU_NAME];
static int g_pressed_frame;
static int g_pressed_timer;
/* Frames left while the upgrade list is on screen; the picked level is previewed on the car meanwhile. */
static int g_up_preview;
static int g_request;
/* The multiplayer's pages (below, "the multiplayer's pages"): the server list's row picked, a server to open once its
   track is loaded, a join awaited. */
static int g_mp_pick = -1, g_mp_host_pending, g_mp_join_pending, g_mp_team, g_mp_book = -1;
/* "mpusedskip" (test): LOAD CIRCUIT not refused for a car in use (the server's own refusal tried, two drivers at once). */
static int g_mp_used_skip;
/* Edit Grid's two panes (sub_4C1390, sub_4C1330, sub_4CEA30): the cars (-1 the host's own, else an AI index) in the left
   pane, then those moved to the right one, in order; -2 ends each. */
#define QUAL_N (GAME_SLOTS + 1)
static int g_qual[2][QUAL_N];
static int g_qual_click_row = -1, g_qual_click_pane = -1;
static long long g_qual_click_t;
static void qual_move(int pane, int row);

static const Rfm *current_rfm(void) {
    return g_rfm >= 0 && g_rfm < g_rfms.count ? &g_rfms.items[g_rfm] : 0;
}

/* The game's log lines (log.txt, main.c). */
static void (*g_log_fn)(const char *line);

void apps_set_log(void (*fn)(const char *line)) {
    g_log_fn = fn;
}

static void apps_log(const char *line) {
    if (g_log_fn) g_log_fn(line);
}

const struct Rfm *apps_rfm(void) {
    return current_rfm();
}

const char *apps_root(void) {
    return g_root;
}

const struct Catalog *apps_catalog(void) {
    return g_cat;
}

const struct RfmList *apps_rfm_list(void) {
    return &g_rfms;
}

/* ---- REPLAY MINIMIZED: the .Vcr files of ReplayDir, the one picked, its description ---- */

static char *g_rp_names;
static int g_rp_count;
static int g_rp_pick;
static int g_rp_listed;
static char g_rp_path[PATH_CAP];
static ReplayFileInfo g_rp_info;
static int g_rp_info_ok = -1; /* -1 not read for the pick */
/* The cars of the replay being loaded, as the opponent field (ai_nth) while a replay session is up: every slot a .Vcr
   can hold (the game's 105). */
#define RP_FIELD REPLAY_SLOTS
static const CatalogItem *g_rf_item[RP_FIELD];
static int g_rf_slot[RP_FIELD];
static unsigned char g_rf_code[RP_FIELD][8]; /* each entry's upgrade code (sub_480A90) */
static int g_rf_count;

static void replay_files_refresh(void) {
    free(g_rp_names);
    g_rp_names = 0;
    g_rp_count = replay_list(g_root, &g_rp_names);
    if (g_rp_pick >= g_rp_count) g_rp_pick = g_rp_count - 1;
    if (g_rp_pick < 0) g_rp_pick = 0;
    g_rp_info_ok = -1;
    g_rp_listed = 1;
}

static const char *replay_file_name(int i) {
    const char *p = g_rp_names;
    if (i < 0 || i >= g_rp_count || !p) return "";
    while (i-- > 0) p += strlen(p) + 1;
    return p;
}

static const ReplayFileInfo *replay_picked(void) {
    char dir[PATH_CAP];
    if (!g_rp_listed) replay_files_refresh();
    if (g_rp_count <= 0) return 0;
    replay_dir(g_root, dir, sizeof(dir));
    snprintf(g_rp_path, sizeof(g_rp_path), "%s%s", dir, replay_file_name(g_rp_pick));
    if (g_rp_info_ok < 0) g_rp_info_ok = replay_file_info(g_rp_path, &g_rp_info);
    return g_rp_info_ok > 0 ? &g_rp_info : 0;
}

const char *apps_replay_path(void) {
    return g_rp_path;
}

int apps_replay_pick(int index) {
    replay_files_refresh();
    if (index >= 0 && index < g_rp_count) g_rp_pick = index;
    g_rp_info_ok = -1;
    replay_picked();
    return g_rp_count;
}

/* The description of the picked file (the port's wording: the game's text is not established). */
static int replay_describe(char *out, size_t cap) {
    static const char *const ses[8] = {"Test Day", "Practice 1", "Practice 2", "Practice 3", "Practice 4", "Qualifying", "Warmup", "Race"};
    const ReplayFileInfo *in = replay_picked();
    int k, n;
    float len;
    if (!in) {
        str_copy(out, cap, g_rp_count > 0 ? "Not a replay file of this version" : "");
        return g_rp_count > 0;
    }
    len = in->end - in->start;
    if (len < 0) len = 0;
    n = snprintf(out, cap, "Track: %s\nSeries: %s\nSession: %s\nVehicles: %d\nLength: %d:%02d\nSize: %ld KB", in->scn, in->rfm,
                 in->session < 8 ? ses[in->session] : "?", in->entries, (int)len / 60, (int)len % 60, in->bytes / 1024);
    for (k = 0; k < in->entries && n > 0 && (size_t)n < cap; k++) {
        if (in->slot[k] == in->player_slot) n += snprintf(out + n, cap - (size_t)n, "\nDriver: %s (%s)", in->entry[k].driver, in->entry[k].veh);
    }
    return 1;
}

int apps_replay_describe(char *out, size_t cap) {
    char text[512], *c;
    if (!replay_describe(text, sizeof(text))) return 0;
    for (c = text; *c; c++) {
        if (*c == '\n') *c = '|';
    }
    str_copy(out, cap, text);
    return 1;
}

static const CatalogItem *vehicle_named(const char *file) {
    int i;
    for (i = 0; g_cat && file[0] && i < g_cat->vehicle_count; i++) {
        const char *p = g_cat->vehicles[i].path, *b = p, *c;
        for (c = p; *c; c++) {
            if (*c == '/' || *c == '\\') b = c + 1;
        }
        if (strcasecmp(b, file) == 0) return &g_cat->vehicles[i];
    }
    return 0;
}

/* PLAY REPLAY: the track of the file (a GDB named as its SCN), our car (its VEH by file name, else the selected car)
   and the other cars found among the installed vehicles, with their slots. */
int apps_replay_prepare(char *gdb, size_t gcap, char *veh, size_t vcap, int *player_slot, int *slots, int cap, int *n) {
    const ReplayFileInfo *in = replay_picked();
    int i, k;
    gdb[0] = veh[0] = 0;
    *n = 0;
    g_rf_count = 0;
    if (!in || !g_cat) return 0;
    {
        /* The header names the SCN file with its extension (spec_replay 8.2): the track whose GDB has its stem. */
        char stem[64], *dot;
        str_copy(stem, sizeof(stem), in->scn);
        if ((dot = strrchr(stem, '.')) != 0 && strcasecmp(dot, ".scn") == 0) *dot = 0;
        for (i = 0; i < g_cat->track_count && !gdb[0]; i++) {
            if (strcasecmp(g_cat->tracks[i].stem, stem) == 0) str_copy(gdb, gcap, g_cat->tracks[i].path);
        }
    }
    if (!gdb[0]) return 0;
    *player_slot = in->player_slot;
    str_copy(veh, vcap, apps_vehicle_path());
    for (k = 0; k < in->entries; k++) {
        const CatalogItem *car = vehicle_named(in->entry[k].veh);
        if (in->slot[k] == in->player_slot) {
            if (car) str_copy(veh, vcap, car->path);
        } else if (car && g_rf_count < RP_FIELD && *n < cap) {
            g_rf_slot[g_rf_count] = in->slot[k];
            memcpy(g_rf_code[g_rf_count], in->entry[k].upgrade, 8);
            g_rf_item[g_rf_count++] = car;
            slots[(*n)++] = in->slot[k];
        }
    }
    return veh[0] != 0;
}

static int net_entry_code(int nth, unsigned char *code);
int apps_ai_upgrade_code(int nth, unsigned char *code) {
    if (net_entry_code(nth, code)) return 1;
    if (!race_replay_mode_on() || nth < 0 || nth >= g_rf_count) return 0;
    memcpy(code, g_rf_code[nth], 8);
    return 1;
}

int apps_replay_upgrade_codes(void (*log)(const char *line)) {
    const ReplayFileInfo *in = replay_picked();
    int k, n = 0;
    phys_set_upgrade_code(0, 0, 0);
    if (!in || !g_cat) return 0;
    for (k = 0; k < in->entries; k++) {
        const CatalogItem *car = vehicle_named(in->entry[k].veh);
        const unsigned char *c = in->entry[k].upgrade;
        if (!car) continue;
        phys_set_upgrade_code(car->path, in->slot[k] != in->player_slot, c);
        n++;
        if (log) {
            char line[200];
            snprintf(line, sizeof(line), "replay: slot %d %s %s, upgrade code %02x%02x%02x%02x %02x%02x%02x%02x", in->slot[k], in->entry[k].veh,
                     in->slot[k] == in->player_slot ? "(the player's)" : "(an AI's)", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]);
            log(line);
        }
    }
    return n;
}

static int replay_field_on(void) {
    return g_rf_count > 0 && race_replay_mode_on();
}

/* The recorded driver of car ai (-1 ours) of the replay being played; 0 outside one. */
static int replay_driver(int ai, char *out, size_t cap) {
    int slot, k;
    if (!race_replay_mode_on() || g_rp_info_ok <= 0) return 0;
    slot = ai < 0 ? g_rp_info.player_slot : ai < g_rf_count ? g_rf_slot[ai] : -1;
    for (k = 0; k < g_rp_info.entries; k++) {
        if (g_rp_info.slot[k] == slot) {
            str_copy(out, cap, g_rp_info.entry[k].driver);
            return 1;
        }
    }
    return 0;
}

static const VehicleDeal *deal_for(const CatalogItem *car) {
    int i;
    for (i = 0; car && i < g_deal_count; i++) {
        if (g_deals[i].path == car->path) {
            return &g_deals[i];
        }
    }
    return 0;
}

static int owned_test(void *ctx, const CatalogItem *car) {
    (void)ctx;
    return career_owned(&g_career, car->path) != 0;
}

static void money_text(int value, char *out, size_t cap) {
    char digits[24];
    char tmp[32];
    int len, i, j = 0;
    snprintf(digits, sizeof(digits), "%d", value < 0 ? -value : value);
    len = (int)strlen(digits);
    if (value < 0) {
        tmp[j++] = '-';
    }
    for (i = 0; i < len && j + 2 < (int)sizeof(tmp); i++) {
        if (i > 0 && (len - i) % 3 == 0) {
            tmp[j++] = ',';
        }
        tmp[j++] = digits[i];
    }
    tmp[j] = 0;
    str_copy(out, cap, tmp);
}

/* ---- vehicle tree expansion ---- */

/* Flags for `need` rows; rows past the old size start closed. */
static unsigned char *fit_flags(unsigned char **flags, int *have, int need) {
    if (need > *have) {
        int cap = *have ? *have : 256;
        while (cap < need) cap *= 2;
        *flags = xrealloc(*flags, (size_t)cap);
        memset(*flags + *have, 0, (size_t)(cap - *have));
        *have = cap;
    }
    return *flags;
}

static unsigned char *tree_open(void) {
    return fit_flags(&g_tree_open_flags, &g_tree_open_n, g_cat->row_count + 1);
}

static unsigned char *track_open(void) {
    return fit_flags(&g_track_open_flags, &g_track_open_n, g_cat->track_row_count + 1);
}

static void open_ancestors_in(const TreeRow *rows, int count, unsigned char *open, int row) {
    int need;
    int i;
    if (row < 0 || row >= count) {
        return;
    }
    need = rows[row].depth - 1;
    for (i = row - 1; i >= 0 && need >= 0; i--) {
        if (rows[i].team_first < 0 && rows[i].depth == need) {
            open[i] = 1;
            need--;
        }
    }
}

static void open_ancestors(int row) {
    open_ancestors_in(g_cat->rows, g_cat->row_count, tree_open(), row);
}

static int picked_track_row(void) {
    int i;
    for (i = 0; i < g_cat->track_row_count; i++) {
        if (g_cat->track_rows[i].team_first >= 0 && g_cat->track_rows[i].team_first == g_cat->track_pick) {
            return i;
        }
    }
    return -1;
}

/* Venue folders start closed except the ones holding the current track. */
static void open_track_ancestors(void) {
    open_ancestors_in(g_cat->track_rows, g_cat->track_row_count, track_open(), picked_track_row());
}

static void reset_tree(void) {
    memset(tree_open(), 0, (size_t)g_tree_open_n);
    open_ancestors(g_cat->row_pick);
    memset(track_open(), 0, (size_t)g_track_open_n);
    open_track_ancestors();
    memset(g_scroll, 0, sizeof(g_scroll));
}

void apps_set_game_mode(int mode) {
    /* The game mode is the player file's Settings Type (dword_755B88): a new mode is written there. */
    if (mode != g_game_mode && g_player[0]) {
        char v[8];
        snprintf(v, sizeof(v), "%d", mode);
        if (profile_set_text("Game Options", "Settings Type", v)) profile_save();
    }
    g_game_mode = mode;
}

void apps_test_game_mode(int mode) {
    nav_set_game_mode(mode);
    g_game_mode = mode;
}

int apps_get_game_mode(void) {
    return g_game_mode;
}

static int g_refill[LIST_KINDS];
static ListKind list_kind(const char *kind);
static void season_vehicle_show(void);
static void standings_make(void);
static char (*g_stand_rows)[200];
static int g_stand_n;
static void champ_next_session(int from, int to);
static void career_race_start(int kind, int grid);
static void career_session_close(int kind, int laps, float best);
static void career_restart(void);
static void career_load_mults(const char *season_name);
/* The helmet (0) and nationality (1) lists of the profile. */
static int names_count(int which);
static const char *names_at(int which, int index);
static const char *names_key(int which);

/* The page where the birth date and location boxes edit the current profile (BASICPROFILEPAGE), and their texts as
   written in its player file. */
/* The single player modes' opponents' filter (PRACT, QUICK, GPRIX Allowed Vehicles; classes_ticks). */
static char g_sp_filter[1024];
/* The menu's one current skin (dword_754FB0, the player file's Player Livery): the path of a skin entry, or ""; and the
   car it was last settled for (its catalog path, a pool string compared by pointer). */
static char g_skin[96];
static const char *g_skin_car;

/* The player's livery for the replay's entry (spec_replay 8.3): the current skin, 0 for the car's default. */
int apps_player_livery(char *out, size_t cap) {
    if (!g_skin[0]) return 0;
    str_copy(out, cap, g_skin);
    return 1;
}
static const Page *g_profile_page;
static char g_birth[TEXTINPUT_LEN], g_location[TEXTINPUT_LEN];
/* The quick chat's page (MULTIPLAYER_QUICKCHAT): TEXTINPUT_QUICKCHAT_0n edits the player file's Quick Chat #n
   ([ CHAT ]), read at the page's entry, kept at its exit and at Enter (sub_4C3910, sub_4C3AA0, sub_4C3BB0;
   spec_interface_restante 3.4). */
#define QUICK_CHATS 6
static const Page *g_qc_page;
static char g_qc[QUICK_CHATS][TEXTINPUT_LEN];
static unsigned g_qc_mask; /* bit n: the page has box n */

static void quick_chat_key(int n, char *out, size_t cap) {
    snprintf(out, cap, "Quick Chat #%d", n + 1);
}

/* Entering a page refills its tree lists from scratch: every folder closed except those holding the current item. */
static int is_slider(const char *kind);
static void slider_page_shown(const Gizmo *g);

void apps_page_shown(const Page *page) {
    int i, has_name = 0, has_birth = 0;
    if (page && str_eq(page->name, "REPLAY_SAVE_OVERWRITE_CONFIRMATION")) {
        /* Save As proposes the name of the file played, without .Vcr (sub_50CB10). */
        const char *p = replay_loaded_path(), *b = p, *c;
        char name[256], *dot;
        for (c = p; *c; c++) {
            if (*c == '/' || *c == '\\') b = c + 1;
        }
        str_copy(name, sizeof(name), b);
        if ((dot = strrchr(name, '.')) != 0 && strcasecmp(dot, ".vcr") == 0) *dot = 0;
        textinput_set("APP_RF_SAVEAS_TEXT", name);
    }
    g_qc_page = 0;
    g_qc_mask = 0;
    for (i = 0; page && i < page->gizmo_count; i++) {
        const char *k = page->gizmos[i].kind;
        if (str_eq(k, "TEXTINPUT_NEWPROFILENAME")) has_name = 1;
        if (str_eq(k, "TEXTINPUT_BIRTHDATE")) has_birth = 1;
        if (strncmp(k, "TEXTINPUT_QUICKCHAT_", 20) == 0 && g_player[0]) {
            int n = atoi(k + 20) - 1;
            char key[24];
            if (n < 0 || n >= QUICK_CHATS) continue;
            quick_chat_key(n, key, sizeof(key));
            if (!profile_get(key, g_qc[n], sizeof(g_qc[n]))) g_qc[n][0] = 0;
            textinput_set(k, g_qc[n]);
            g_qc_mask |= 1u << n;
            g_qc_page = page;
        }
    }
    /* A page with the new profile's name is a creation form: its boxes start empty. Elsewhere the birth date and
       location are the current profile's ([ DRIVER ] Birth Date, Location). */
    g_profile_page = 0;
    if (has_name) {
        textinput_set("TEXTINPUT_NEWPROFILENAME", "");
        textinput_set("TEXTINPUT_BIRTHDATE", "");
        textinput_set("TEXTINPUT_LOCATION", "");
    } else if (has_birth && g_player[0]) {
        profile_get("Birth Date", g_birth, sizeof(g_birth));
        profile_get("Location", g_location, sizeof(g_location));
        textinput_set("TEXTINPUT_BIRTHDATE", g_birth);
        textinput_set("TEXTINPUT_LOCATION", g_location);
        g_profile_page = page;
    }
    for (i = 0; page && i < page->gizmo_count; i++) {
        ListKind kind = list_kind(page->gizmos[i].kind);
        if (kind == LIST_VEHICLE_TREE) {
            memset(tree_open(), 0, (size_t)g_tree_open_n);
            open_ancestors(g_cat->row_pick);
        } else if (kind == LIST_TRACK_TREE) {
            memset(track_open(), 0, (size_t)g_track_open_n);
            open_track_ancestors();
        } else if (kind == LIST_REPLAY_FILES) {
            g_rp_listed = 0;
        } else if (kind == LIST_SEASON_VEHICLES) {
            season_vehicle_show();
        } else if (kind == LIST_STANDINGS) {
            /* The drivers' standings are made again at each opening of the page (+0x5C, spec_championnat 13 No. 1). */
            standings_make();
        } else {
            if (str_eq(page->gizmos[i].kind, "APP_ANIMATION_CREDITS")) credits_reset();
            continue;
        }
        g_scroll[kind] = 0;
        g_refill[kind] = 1;
    }
    /* The controller presets of the page's PRESETS spinner are read again. */
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (str_eq(page->gizmos[i].kind, "APP_DROPDOWNSPINBOX_CONTROLLERFILE")) {
            controls_presets_scan();
            break;
        }
    }
    /* The force feedback strength slider takes its value from the controller file's keys (+0x5C, sub_4DF0C0). */
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (str_eq(page->gizmos[i].kind, "APP_SLIDER_FORCEFEEDBACKSTRENGTH")) {
            settings_ffb_strength_load();
            break;
        }
    }
    /* Every slider's refresh at the page's display (+0xA0): its pixel back to 0 (spec_pages_osc 1.5). */
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (is_slider(page->gizmos[i].kind)) slider_page_shown(&page->gizmos[i]);
    }
    /* The setups page reads its folders again; the save dialog takes its proposed name. */
    if (page) garage_page_shown(page->name);
    g_refill[LIST_SETUP_FOLDERS] = g_refill[LIST_SETUP_FILES] = 1;
}

static void select_saved_vehicle(void) {
    char path[PATH_CAP];
    int i;
    if (g_career.single_player_vehicle[0]) {
        /* Relative to the game folder ("GAMEDATA\VEHICLES\..."), found without case. */
        career_full_path(&g_career, g_career.single_player_vehicle, path, sizeof(path));
        if (content_select_vehicle(g_cat, path)) {
            return;
        }
    }
    for (i = 0; i < g_cat->visible_count; i++) {
        const CatalogItem *car = &g_cat->vehicles[g_cat->visible[i]];
        if (career_owned(&g_career, car->path) && content_select_vehicle(g_cat, car->path)) {
            return;
        }
    }
}

/* A vehicle path in the form the game writes in the player file and the career: relative to the game folder, '\'
   separated, in capitals ("GAMEDATA\VEHICLES\NATIONALSTOCKCAR\...\NSC06_01.VEH"). */
static void game_vehicle_path(const char *path, char *out, size_t cap) {
    char *p;
    career_relative_file(&g_career, path, out, cap);
    for (p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

/* The player file's [ DRIVER ] keys of the vehicle (Vehicle File, Team, Original Driver), as the game saves its player
   object. */
static void plr_vehicle(const CatalogItem *car) {
    char rel[256];
    if (!car || !g_player[0]) return;
    game_vehicle_path(car->path, rel, sizeof(rel));
    profile_set_text("DRIVER", "Vehicle File", rel);
    profile_set_text("DRIVER", "Team", content_field(car, "Team"));
    profile_set_text("DRIVER", "Original Driver", content_field(car, "Driver"));
    profile_save();
}

/* The right to drive (sub_471150 as a landmark), from the rFm's DriveAnyUnlocked: 0 an owned vehicle, 1 an unlocked one
   (experience at least UnlockExperience), 2 any vehicle. */
static int vehicle_allowed(const CatalogItem *car) {
    const Rfm *rfm = current_rfm();
    int mode = rfm ? rfm->drive_any_unlocked : 1;
    if (!car) return 0;
    if (mode >= 2) return 1;
    if (mode == 0) return career_owned(&g_career, car->path) != 0;
    return career_owned(&g_career, car->path) != 0 || g_career.experience >= car->unlock_experience;
}

static void remember_vehicle(void) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    if (!car) {
        return;
    }
    /* SinglePlayerVehicle: the game's form (relative to the game folder), kept as read when it names this car. */
    if (career_set_player_vehicle(&g_career, car->path)) career_save(&g_career);
    plr_vehicle(car);
    /* A locked car: the experience missing, in the message line (spec_menus_avant_piste 4.2). */
    if (!career_owned(&g_career, car->path) && g_career.experience < car->unlock_experience) {
        snprintf(g_msg, sizeof(g_msg), "%s %d", lang_tr("Additional experience points needed:"), car->unlock_experience - g_career.experience);
    }
}

/* A championship option changed: like the game's save of the player file, the career file gets it. */
static void save_career(void) {
    if (g_career.path[0]) career_save(&g_career);
}

static void refilter(void) {
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
}

/* The folders of Mods offline only (apps_mods_online): the series in use offline when the multiplayer took them away,
   the series only in a folder no server can run. */
static char g_offline_rfm[64];
static char g_folder_rfm[64];
static int series_in_folder(const char *file);

/* The current rFm in the player file (Game Description), as the game saves its player object. */
static void save_choice(void) {
    const Rfm *rfm = current_rfm();
    /* the player's own choice: a series only in a folder (online) is no longer the one in use (apps_mods_online) */
    g_folder_rfm[0] = 0;
    if (!g_player[0]) return;
    profile_set_text("DRIVER", "Game Description", rfm ? rfm->file : "");
    profile_save();
}

static void helmets_invalidate(void);
static void series_refresh(const Rfm *rfm);
static void classes_build(void);
static void classes_all(char *out, size_t cap);
static void ensure_classes(void);
static int g_classes_rfm = -2; /* the rFm whose class table is made (made when first needed) */
static void classes_ticks(void);
static void filter_to_plr(void);
static void auto_opponents(void);

/* The seed of the game's generator when a mod loads: the clock in milliseconds, as the game's GetTickCount, unless a
   test run fixed it (apps_test_seed). */
static int g_seed_fixed;
static unsigned g_seed;

void apps_test_seed(unsigned seed) {
    g_seed_fixed = 1;
    g_seed = seed;
}

/* The championship's AI DRIVERS (APP_SPINBOX_CH_NUMOPPONENTS; sub_4D9BA0 as a landmark, spec_nombre_adversaires 2.3):
   from Min Championship Opponents to Max Opponents, the picked season's own keys first (the game's lookup,
   sub_5BE880), 2 and 19 without either; the value is brought into that range each time the spinner shows it, the low
   bound first. No more than the field the session takes (ai_opponents_max). */
static void champ_opponents_bounds(void) {
    const Rfm *rfm = current_rfm();
    const RfmSeason *rs = rfm && g_season >= 0 && g_season < rfm->season_count ? &rfm->seasons[g_season] : 0;
    int most = rfm_max_opponents(rfm, rs);
    if (most > ai_opponents_max()) most = ai_opponents_max();
    settings_limit("GAMEOPT_opponents", (float)most);
    settings_floor("GAMEOPT_opponents", (float)rfm_min_champ_opponents(rfm, rs));
}

static void quoted_value(const char *text, const char *key, char *out, size_t cap);

/* The career's deals: each installed vehicle's price and experience (the catalogue's pointers). */
static void deals_build(void) {
    int i;
    g_deal_count = 0;
    free(g_deals);
    g_deals = xmalloc((size_t)(g_cat->vehicle_count + 1) * sizeof(VehicleDeal));
    for (i = 0; i < g_cat->vehicle_count; i++) {
        VehicleDeal *deal = &g_deals[g_deal_count++];
        deal->path = g_cat->vehicles[i].path;
        deal->stem = g_cat->vehicles[i].stem;
        deal->base_price = g_cat->vehicles[i].base_price;
        deal->unlock_experience = g_cat->vehicles[i].unlock_experience;
    }
}

/* The series' archive (port choice ~Mod Archives, modfs.h; PORTING "Mod archives (port choice)"): the archive that
   holds the rFm of the series opened is read before the game's folder and the other archives while it is the series.
   What the menus keep of the files that change is read again, as the game reads its mod's files when it loads one: the
   catalogue (its VEH, GDB, HDV... and the files they name; the career's deals with it), the cars' sounds and the
   menus' sounds, the models and physics kept, a MAS's directory (mas.c, at its next lookup). UIData's interface is read
   at the start only, as the game reads it; the shaders too, unless the port's choice ~Series Refresh reads them again
   (series_refresh). */
static void series_files(const Rfm *rfm) {
    ModfsChange c;
    char line[400];
    uint64_t t0 = thread_now_us(), t_cat = 0;
    modfs_select(rfm ? rfm->path : "", apps_log, &c);
    if (!c.files) return;
    if (c.catalog && g_cat) {
        uint64_t t1 = thread_now_us();
        /* The career of the series left is saved before its deals go with the catalogue (open_mod opens the new one). */
        if (g_career.path[0]) career_save(&g_career);
        career_close(&g_career);
        memset(&g_career, 0, sizeof(g_career));
        content_scan(g_root);
        deals_build();
        g_upgrades_for[0] = 0;
        t_cat = thread_now_us() - t1;
    }
    sound_files_changed();
    spin_drop_bodies();
    phys_defs_clear();
    snprintf(line, sizeof(line),
             "mods: the series' change read again: %s (%.1f ms), the cars' and the menus' sounds, the models and physics kept; %d of "
             "UIData's files stay as read at the start, the shaders too %s; %.1f ms in all",
             c.catalog ? "the catalogue" : "not the catalogue (none of its files changed)", (double)t_cat / 1000.0, c.ui,
             port_on(PORT_SERIES_REFRESH) ? "until ~Series Refresh reads them again" : "(~Series Refresh 0)",
             (double)(thread_now_us() - t0) / 1000.0 + (double)c.us / 1000.0);
    apps_log(line);
}

/* The profile's series at the start, before the menus read their files (main.c): the full path of the rFm file the
   first profile's Game Description names (SRGrandPrix05.rfm without one, as load_profile), found under GamesDir at
   any depth; "" when none. */
static int rfm_file_under(const char *dir, const char *name, char *out, size_t cap, int depth) {
    PlatDirEntry ent;
    int d = plat_dir_open(dir), found = 0;
    if (d < 0) return 0;
    while (!found && plat_dir_read(d, &ent) > 0) {
        char path[PATH_CAP];
        snprintf(path, sizeof(path), "%s/%s", dir, ent.name);
        if (ent.st.is_dir) {
            if (depth < 8 && strcmp(ent.name, ".") && strcmp(ent.name, "..")) found = rfm_file_under(path, name, out, cap, depth + 1);
        } else if (strcasecmp(ent.name, name) == 0) {
            str_copy(out, cap, path);
            found = 1;
        }
    }
    plat_dir_close(d);
    return found;
}

/* The profile the program starts with when it is not the first one (apps_profile_want): the dedicated server's own. */
static char g_profile_want[64];

void apps_profile_want(const char *name) {
    str_copy(g_profile_want, sizeof(g_profile_want), name ? name : "");
}

void apps_start_series(const char *root, char *out, size_t cap) {
    char game[96] = "", rel[128], dir[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0, n;
    out[0] = 0;
    if (g_profile_want[0]) {
        snprintf(dir, sizeof(dir), "%s/UserData/%s/%s.PLR", plat_own_root(root), g_profile_want, g_profile_want);
        if (read_file(dir, &data, &size)) {
            quoted_value((const char *)data, "Game Description", game, sizeof(game));
            free(data);
        }
    } else if (profile_scan(root) > 0 && read_file(profile_path(0), &data, &size)) {
        quoted_value((const char *)data, "Game Description", game, sizeof(game));
        free(data);
    }
    if (!game[0]) str_copy(game, sizeof(game), "SRGrandPrix05.rfm");
    rfm_config_ini_value(root, "GamesDir", "rFm\\", rel, sizeof(rel));
    n = strlen(rel);
    while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
    if (resolve_from(root, rel, dir, sizeof(dir))) rfm_file_under(dir, game, out, cap, 0);
}

static void open_mod(int index) {
    const Rfm *rfm;
    char mp[256];
    /* The system's cursor waits while the mod loads (shape 1, sub_4654D0; spec_pc_video 9.2), the normal one after. */
    display_cursor_wait(1);
    g_rfm = index;
    g_season = -1;
    g_season_vehicle = -1;
    rfm = current_rfm();
    series_files(rfm);
    /* As the game loading a mod (sub_5BD200, then sub_5BD2A0 as landmarks; PORTING "The game's random generator"): the
       generator seeded with the clock, its two shared tables of 256 drawn, then one more draw and one step of their
       counter. */
    game_srand(g_seed_fixed ? g_seed : (unsigned)(thread_now_us() / 1000u));
    particles_random_tables();
    (void)game_rand();
    (void)particles_u();
    /* Its ConfigOverrides replace Config.ini's folders while it is active (spec_reglages E.4): the helmet list and
       the music folder are read again. */
    rfm_set_current(rfm);
    /* The language dictionary read again, its LanguagesDir / LanguagesFile from the rFm's ConfigOverrides first
       (sub_4654D0 then sub_4636A0; spec_langue 1.2). */
    lang_load(g_root, glview_log);
    helmets_invalidate();
    sound_config_changed();
    spin_set_vehicles_dir(rfm ? rfm->vehicles_dir : "");
    series_refresh(rfm);
    g_cat->only_owned = 0;
    content_filter(g_cat, rfm, owned_test, 0);
    g_classes_rfm = -2;
    /* The career of the rFm left is saved first (its current season takes the championship options), then the new
       one's current season gives them (spec_reglages E.3). A new career starts with every class of the rFm's vehicles
       as its opponents' filter and the player file's multiplayer filter. Without a profile (first start) there is no
       career file. */
    if (g_career.path[0]) career_save(&g_career);
    if (g_player[0]) {
        profile_get("MULTI Allowed Vehicles", mp, sizeof(mp));
        int opened = career_open(&g_career, g_root, g_player, rfm, g_deals, g_deal_count, "", mp);
        {
            /* The multipliers (sub_4738D0) with the player file's Season (spec_carriere 1.4). */
            char season_name[128] = "";
            profile_get("Season", season_name, sizeof(season_name));
            career_load_mults(season_name);
        }
        if (opened == 2) {
            /* A new career: the class table is made now (else only when the opponents' page needs it). */
            ensure_classes();
            classes_all(g_career.sp_filter, sizeof(g_career.sp_filter));
            if (!g_career.mp_filter[0]) str_copy(g_career.mp_filter, sizeof(g_career.mp_filter), g_career.sp_filter);
            classes_ticks();
            career_save(&g_career);
            if (g_career.vehicle_count > 0) {
                /* The first starting vehicle becomes the player file's Vehicle File, then Auto-change Opponent List
                   (sub_474BE0). */
                char first[PATH_CAP];
                career_full_path(&g_career, g_career.vehicles[0].file, first, sizeof(first));
                if (content_select_vehicle(g_cat, first)) {
                    remember_vehicle();
                    auto_opponents();
                }
            }
        }
    } else {
        career_close(&g_career);
        memset(&g_career, 0, sizeof(g_career));
        str_copy(g_career.game_root, sizeof(g_career.game_root), g_root);
        if (rfm) {
            g_career.money = rfm->starting_money;
            g_career.experience = rfm->starting_experience;
        }
    }
    /* The career's filter into the single player modes' at each loading of the mod (sub_4654D0); without one, the player
       file's own. */
    if (g_career.sp_filter[0]) str_copy(g_sp_filter, sizeof(g_sp_filter), g_career.sp_filter);
    else if (!g_player[0] || !profile_get("PRACT Allowed Vehicles", g_sp_filter, sizeof(g_sp_filter))) g_sp_filter[0] = 0;
    g_career_gen++;
    if (g_classes_rfm == g_rfm) classes_ticks();
    career_season_to_settings(&g_career);
    filter_to_plr();
    select_saved_vehicle();
    reset_tree();
    g_upgrades_for[0] = 0;
    {
        /* AI DRIVERS goes up to the rFm's Max Opponents, 19 when it has none (sub_4E4420, spec_menus_seance_options
           6.2, C13; spec_nombre_adversaires 2.2), and no higher than the field the session will take (ai_opponents_max:
           the game's 103, the console's ~Max Opponents): the spinner offers no car that would not race. */
        int most = rfm && rfm->max_opponents > 0 ? rfm->max_opponents : 19;
        if (most > ai_opponents_max()) most = ai_opponents_max();
        settings_limit("QUICK Opponents", (float)most);
        settings_limit("Starting Pos", (float)most + 1);
        champ_opponents_bounds();
    }
    {
        /* Owned vehicles of the career file found among the installed ones, and the car taken. */
        int owned = 0, k;
        const CatalogItem *car = content_selected_vehicle(g_cat);
        for (k = 0; k < g_cat->vehicle_count; k++) {
            if (career_owned(&g_career, g_cat->vehicles[k].path)) owned++;
        }
        snprintf(g_status, sizeof(g_status), "%s: %d cars, %d tracks, owned %d/%d, %s", rfm ? rfm->name : "?", g_cat->visible_count,
                 g_cat->visible_track_count, owned, g_career.vehicle_count, car ? car->stem : "-");
    }
    display_cursor_wait(0);
}

/* Entering the menus (sub_4E86D0 as a landmark; at start and when a session is left): a vehicle the player may not
   drive gives way to the first one he may, owned (DriveAnyUnlocked 0) or unlocked (1), with the game's message. M: the
   moment and the third message ("Reverted to previous vehicle") are not established. */
void apps_career_seat(const char *veh_path, int mirror, float a, float b) {
    OwnedVehicle *v = g_career.path[0] && veh_path && veh_path[0] ? career_owned(&g_career, veh_path) : 0;
    if (!v) return;
    if (mirror) {
        v->mirror[0] = a;
        v->mirror[1] = b;
    } else {
        v->seat[0] = a;
        v->seat[1] = b;
    }
}

void apps_menus_entered(void) {
    const CatalogItem *car = g_cat ? content_selected_vehicle(g_cat) : 0;
    const Rfm *rfm = current_rfm();
    int i;
    if (!g_cat || !rfm || !g_player[0] || (car && vehicle_allowed(car))) return;
    for (i = 0; i < g_cat->visible_count; i++) {
        const CatalogItem *c = &g_cat->vehicles[g_cat->visible[i]];
        if (vehicle_allowed(c) && content_select_vehicle(g_cat, c->path)) {
            open_ancestors(g_cat->row_pick);
            if (career_set_player_vehicle(&g_career, c->path)) career_save(&g_career);
            plr_vehicle(c);
            str_copy(g_msg, sizeof(g_msg), lang_tr(rfm->drive_any_unlocked == 0 ? "Reverted to owned vehicle" : "Reverted to unlocked vehicle"));
            return;
        }
    }
}

static void quoted_value(const char *text, const char *key, char *out, size_t cap) {
    const char *p = strstr(text, key);
    size_t n = 0;
    out[0] = 0;
    if (!p || !(p = strchr(p, '='))) {
        return;
    }
    p++;
    while (*p == ' ' || *p == '"') {
        p++;
    }
    while (p[n] && p[n] != '"' && p[n] != '\r' && p[n] != '\n' && n + 1 < cap) {
        out[n] = p[n];
        n++;
    }
    out[n] = 0;
}

/* The profile's series: Game Description of its PLR. Older builds kept it in UserData/<player>/rfvita.ini (the port's
   own file): that value, the one in use, goes to the PLR and the file is removed. */
static void profile_series(char *game, size_t cap) {
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    game[0] = 0;
    profile_get("Game Description", game, cap);
    snprintf(path, sizeof(path), "%s/UserData/%s/rfvita.ini", plat_own_root(g_root), g_player);
    if (read_file(path, &data, &size)) {
        char old[96];
        quoted_value((char *)data, "Game Description", old, sizeof(old));
        free(data);
        if (old[0]) {
            str_copy(game, cap, old);
            profile_set_text("DRIVER", "Game Description", old);
            profile_save();
        }
        plat_remove(path);
    }
}

/* KnownRFMs.ini (sub_45BD50 as a landmark): the rFm files of GamesDir against SaveDir\KnownRFMs.ini. New ones rewrite
   the file and, unless it did not exist yet (the very first start), the first new one becomes the series. Returns the
   index of that series, -1. */
static int known_rfms(void) {
    static const char k_head[] = "// Known RFMs so we can detect new mods and automatically bring them up after they are installed";
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    int i, first_new = -1, existed;
    snprintf(path, sizeof(path), "%s/UserData/KnownRFMs.ini", plat_own_root(g_root));
    existed = read_file(path, &data, &size);
    for (i = 0; i < g_rfms.count; i++) {
        const char *p = existed ? (const char *)data : "";
        int known = 0;
        size_t n = strlen(g_rfms.items[i].file);
        while (*p && !known) {
            const char *e = p;
            while (*e && *e != '\r' && *e != '\n') e++;
            if ((size_t)(e - p) == n && strncasecmp(p, g_rfms.items[i].file, n) == 0) known = 1;
            p = *e ? e + 1 : e;
        }
        if (!known && first_new < 0) first_new = i;
    }
    free(data);
    if (first_new >= 0 || !existed) {
        char *text = xmalloc(sizeof(k_head) + 4 + (size_t)g_rfms.count * 72);
        size_t n = (size_t)sprintf(text, "%s\r\n", k_head);
        for (i = 0; i < g_rfms.count; i++) n += (size_t)sprintf(text + n, "%s\r\n", g_rfms.items[i].file);
        write_file(path, text, n);
        free(text);
    }
    return existed ? first_new : -1;
}

/* The circuit of the menu at start: the player file's Scene File (its folder and name, without case), M. */
static void select_scene_file(void) {
    char scene[256], want[PATH_CAP], *p, *dot;
    const char *name, *folder;
    int i;
    if (!g_player[0] || !profile_get("Scene File", scene, sizeof(scene)) || !scene[0]) return;
    for (p = scene; *p; p++) {
        if (*p == '\\') *p = '/';
    }
    dot = strrchr(scene, '.');
    if (dot && !strchr(dot, '/')) *dot = 0;
    name = strrchr(scene, '/');
    if (!name) return;
    *(char *)name = 0;
    name++;
    folder = strrchr(scene, '/');
    folder = folder ? folder + 1 : scene;
    snprintf(want, sizeof(want), "%s/%s", folder, name);
    for (i = 0; i < g_cat->visible_track_count; i++) {
        const CatalogItem *t = &g_cat->tracks[g_cat->visible_tracks[i]];
        char dir[PATH_CAP];
        const char *f;
        parent_of(t->path, dir, sizeof(dir));
        f = strrchr(dir, '/');
        f = f ? f + 1 : dir;
        if (strcasecmp(t->stem, name) == 0 && strcasecmp(f, folder) == 0) {
            g_cat->track_pick = i;
            open_track_ancestors();
            return;
        }
    }
}

/* The player file's [ SCENE ] keys of the circuit loaded: Scene File and AI Database File relative to the game
   folder with TracksDir as written in Config.ini ("GAMEDATA\LOCATIONS\Brianza\Brianza_JR\Brianza_JR.SCN"), the folders
   and files with the case found on the card. */
static void plr_scene(const CatalogItem *track) {
    char tracks_rel[128], tracks_abs[PATH_CAP], dir[PATH_CAP], file[PATH_CAP], value[400], *p;
    const char *rest;
    size_t n;
    if (!track || !g_player[0]) return;
    /* Config.ini's TracksDir (written in capitals by the game's Config.ini; the same when the card has no Config.ini). */
    rfm_config_value(g_root, "TracksDir", "GAMEDATA\\LOCATIONS\\", tracks_rel, sizeof(tracks_rel));
    n = strlen(tracks_rel);
    while (n > 0 && (tracks_rel[n - 1] == '\\' || tracks_rel[n - 1] == '/')) tracks_rel[--n] = 0;
    if (!resolve_from(g_root, tracks_rel, tracks_abs, sizeof(tracks_abs))) return;
    parent_of(track->path, dir, sizeof(dir));
    n = strlen(tracks_abs);
    if (strncasecmp(dir, tracks_abs, n) != 0) return;
    rest = dir + n;
    while (*rest == '/') rest++;
    {
        static const char *const ext[2] = {".scn", ".aiw"};
        static const char *const key[2] = {"Scene File", "AI Database File"};
        int k;
        for (k = 0; k < 2; k++) {
            char want[96];
            const char *base;
            snprintf(want, sizeof(want), "%s%s", track->stem, ext[k]);
            if (find_ci(dir, want, file, sizeof(file))) {
                base = strrchr(file, '/');
                base = base ? base + 1 : file;
            } else {
                /* Not on the card: the game's form, the extension in capitals. */
                snprintf(want, sizeof(want), "%s%s", track->stem, k ? ".AIW" : ".SCN");
                base = want;
            }
            snprintf(value, sizeof(value), "%s\\%s\\%s", tracks_rel, rest, base);
            for (p = value; *p; p++) {
                if (*p == '/') *p = '\\';
            }
            profile_set_text("SCENE", key[k], value);
        }
    }
    profile_set_text("SCENE", "Scene Description", track->stem);
    profile_save();
}

static void refresh_upgrades(void);

/* The player vehicle's classes as FavoriteAndFixedSetups.gal files them (sub_4786C0 with the upgrade class): each
   element of the VEH Classes (between spaces, commas, tabs) that is not a class of its upgrade file, each followed by a
   space, then the class its installed upgrades score; a last space dropped. */
static const char *gal_vehicle_classes(void) {
    static char out[256];
    const CatalogItem *car = content_selected_vehicle(g_cat);
    char list[256], *tok, *save = 0;
    size_t n = 0;
    out[0] = 0;
    if (!car) return out;
    refresh_upgrades();
    str_copy(list, sizeof(list), car->classes ? car->classes : "");
    for (tok = strtok_r(list, " ,\t\n", &save); tok; tok = strtok_r(0, " ,\t\n", &save)) {
        int k, upgrade_class = 0;
        for (k = 0; k < g_upgrades.class_count; k++) {
            if (strcasecmp(tok, g_upgrades.classes[k].name) == 0) upgrade_class = 1;
        }
        if (!upgrade_class && n + strlen(tok) + 2 < sizeof(out)) n += (size_t)snprintf(out + n, sizeof(out) - n, "%s ", tok);
    }
    snprintf(out + n, sizeof(out) - n, "%s", upgrades_score_class(&g_upgrades, career_owned(&g_career, car->path)));
    n = strlen(out);
    if (n > 0 && out[n - 1] == ' ') out[n - 1] = 0;
    return out;
}

/* The mod's tracks for the garage's Settings folders (the game's track list): GDB and SettingsFolder as written. */
static int mod_tracks(GarageTrack *out, int cap) {
    int i, n = 0;
    for (i = 0; i < g_cat->visible_track_count && n < cap; i++) {
        const CatalogItem *t = &g_cat->tracks[g_cat->visible_tracks[i]];
        out[n].gdb = t->path;
        out[n].folder = content_field(t, "SettingsFolder");
        n++;
    }
    return n;
}

/* A profile becomes the current one (start, the list, a creation, a deletion): its player file, options, garage
   folder, series (Game Description) and career, the circuit of its Scene File, then the right to drive. */
static void load_profile(const char *name) {
    char game[96];
    int index;
    if (g_career.path[0]) career_save(&g_career);
    career_close(&g_career);
    memset(&g_career, 0, sizeof(g_career));
    g_player[0] = 0;
    game[0] = 0;
    if (name && name[0] && profile_open(g_root, name)) {
        str_copy(g_player, sizeof(g_player), profile_current());
        profile_series(game, sizeof(game));
        /* The current skin is the player file's Player Livery (dword_754FB0), settled on the car shown. */
        if (!profile_get("Player Livery", g_skin, sizeof(g_skin))) g_skin[0] = 0;
        g_skin_car = 0;
        {
            /* The game mode of the last start: Settings Type (dword_755B88, 0 to 6, the player file's value as the
               game keeps it). */
            char v[16];
            int mode;
            if (profile_get("Settings Type", v, sizeof(v)) && (mode = atoi(v)) >= 0 && mode <= 6 && !race_active()) {
                nav_set_game_mode(mode);
                g_game_mode = mode;
            }
        }
    }
    settings_load(g_root, g_player);
    /* The profile's display keys (Delay Video Swap, Max Framerate, the sleeps, Sky Update Frames...; display.h). */
    display_plr_keys();
    /* The game's path of the commands reads the profile's controller file (nothing on the Vita's). */
    controls_set_player(g_root, g_player);
    garage_set_player(g_root, g_player, profile_header_line(g_root));
    {
        /* Keep Received Setups 2 ("keep until exit"): the game empties the received setups' folder at its start
           (Game::Enter -> sub_52C180), the profile's of the start. */
        static int start_done;
        if (!start_done && g_player[0] && (int)settings_value("Keep Received Setups", 1) == 2) garage_received_clear();
        start_done |= g_player[0] != 0;
    }
    garage_set_sources(gal_vehicle_classes, mod_tracks);
    /* The game writes FavoriteAndFixedSetups.gal with the player file (sub_45C3B0). */
    profile_set_save_hook(garage_gal_save);
    index = rfm_find(&g_rfms, game[0] ? game : "SRGrandPrix05.rfm");
    /* (the dedicated server reads the archives of Mods only: its profile's series only in a folder cannot be run) */
    if (index < 0) series_in_folder(game);
    if (index < 0) index = rfm_find(&g_rfms, "SRGrandPrix05.rfm");
    if (index < 0 && g_rfms.count > 0) index = 0;
    open_mod(index);
    select_scene_file();
    apps_menus_entered();
}

int apps_first_start(void) {
    return !g_player[0];
}

/* Port measure of the start: the catalogue, the profile (PLR, options, career, classes), KnownRFMs.ini, in ms. */
static unsigned g_init_ms[4];

void apps_init_timing(char *out, size_t cap) {
    snprintf(out, cap, "menu init: catalogue + rFm %u ms, profile (PLR, options, career, classes) %u ms, KnownRFMs %u ms, total %u ms",
             g_init_ms[0], g_init_ms[1], g_init_ms[2], g_init_ms[3]);
}

static int text_enter(const char *kind, const char *text);

int apps_init(const char *root, const char *ui_dir, const Menu *menu) {
    int fresh;
    uint64_t t0 = thread_now_us(), t1, t2;
    g_menu = menu;
    /* The session's chat box takes its line at Enter (sub_4C3BB0). */
    textinput_set_enter_hook(text_enter);
    str_copy(g_root, sizeof(g_root), root);
    str_copy(g_ui_dir, sizeof(g_ui_dir), ui_dir);
    g_cat = content_scan(root);
    rfm_scan(root, &g_rfms);
    deals_build();
    settings_on_season_change(save_career);
    race_set_next_hook(champ_next_session);
    race_set_career_hooks(career_race_start, career_session_close, career_restart);
    t1 = thread_now_us();
    /* The first *.PLR under UserData (sub_45F290); none: the first start's pages (main.c opens FIRST_PROFILE_PAGE). */
    profile_scan(root);
    if (g_profile_want[0]) {
        /* The dedicated server's own profile (UserData/DedicatedServer/DedicatedServer.plr, spec_multijoueur 1.3, 7.2),
           which the profile lists leave out: made when it is missing, as the dedicated program's first start. */
        if (!profile_open(g_root, g_profile_want)) profile_create(g_root, g_profile_want, "", "", "");
        load_profile(g_profile_want);
    } else {
        load_profile(profile_count() > 0 ? profile_name(0) : "");
    }
    t2 = thread_now_us();
    fresh = known_rfms();
    if (fresh >= 0 && fresh != g_rfm) {
        open_mod(fresh);
        save_choice();
        apps_menus_entered();
    }
    g_init_ms[0] = (unsigned)((t1 - t0) / 1000u);
    g_init_ms[1] = (unsigned)((t2 - t1) / 1000u);
    g_init_ms[2] = (unsigned)((thread_now_us() - t2) / 1000u);
    g_init_ms[3] = (unsigned)((thread_now_us() - t0) / 1000u);
    return g_cat->vehicle_count;
}

static ListKind list_kind(const char *kind) {
    static const struct { const char *kind; ListKind list; } map[] = {
        {"APP_SELBOX_SERIESLIST", LIST_SERIES},
        {"APP_SELBOX_VEHICLETREELIST", LIST_VEHICLE_TREE},
        {"APP_UNIQUE_SELBOX_VEHICLEFILELIST", LIST_VEHICLE_FILES},
        {"APP_SELBOX_VEHICLELIST", LIST_VEHICLES},
        {"APP_SELBOX_SEASONVEHICLELIST", LIST_SEASON_VEHICLES},
        {"APP_SELBOX_HELMETLIST", LIST_HELMETS},
        {"APP_SELBOX_NATIONALITYLIST", LIST_NATIONS},
        {"APP_UNIQUE_DISPLAY_TRACKSTATS", LIST_TRACKSTATS},
        {"APP_TEXTVALUE_DRIVERSTATS", LIST_DRIVER_STATS},
        {"APP_SELBOX_TEAMLIST", LIST_TEAMS},
        {"APP_SELBOX_UPGRADETREELIST", LIST_UPGRADES},
        {"APP_SELBOX_TRACKTREELIST", LIST_TRACK_TREE},
        {"APP_SELBOX_TRACKLIST", LIST_TRACKS},
        {"APP_SELBOX_SKINLIST", LIST_SKINS},
        {"APP_SELBOX_SEASONLIST", LIST_SEASONS},
        {"APP_SELBOX_OPPONENTFILTER", LIST_OPP_FILTER},
        {"APP_SELBOX_OPPONENTLIST", LIST_OPP_CARS},
        {"APP_UNIQUE_SELBOX_CH_PRERACEDRIVERSTANDINGS", LIST_STANDINGS},
        {"APP_SELBOX_CH_DRIVERSTANDINGS", LIST_STANDINGS},
        {"APP_UNIQUE_SELBOX_RACEGRID", LIST_RACEGRID},
        {"APP_UNIQUE_SELBOX_RACEGRID_MONITOR_IRC", LIST_RACEGRID},
        {"APP_SELBOX_RFMDESCRIPTION", LIST_DESC_RFM},
        {"APP_SELBOX_VEHICLEDESCRIPTION", LIST_DESC_VEHICLE},
        {"APP_SELBOX_TRACKDESCRIPTION", LIST_DESC_TRACK},
        {"APP_SELBOX_UPGRADEDESCRIPTION", LIST_DESC_UPGRADE},
        {"APP_SELBOX_SKINDESCRIPTION", LIST_DESC_SKIN},
        {"APP_UNIQUE_SELBOX_CONTROLCONFIGLIST", LIST_CONTROLS},
        {"APP_UNIGUE_SELBOX_CONTROLCONFIGLISTRT", LIST_CONTROLS},
        {"APP_UNIQUE_SELBOX_REPLAYFILELIST", LIST_REPLAY_FILES},
        {"APP_SELBOX_REPLAYDESCRIPTION", LIST_DESC_REPLAY},
        {"APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERLIST", LIST_SETUP_FOLDERS},
        {"APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERCONTENTDISPLAY", LIST_SETUP_FILES},
        {"APP_SELBOX_MULTIPLAYERCHAT", LIST_CHAT},
        /* The multiplayer's pages (spec_multijoueur 3.2, 3.6): the server list, the host's and the client's grids. */
        {"APP_UNIQUE_SELBOX_MULTIPLAYER_GAMELIST", LIST_MP_GAMES},
        {"APP_SELBOX_MULTIPLAYER_GAMELIST_SLAVE", LIST_MP_GAMES},
        {"APP_UNIQUE_SELBOX_HOSTRACEGRID", LIST_RACEGRID},
        {"APP_UNIQUE_SELBOX_CLIENTRACEGRID", LIST_RACEGRID},
        /* CLIENT TEAM SELECT (spec_multijoueur 3.5): the server's series' vehicles, as the vehicle page's lists. */
        {"APP_UNIQUE_SELBOX_VEHICLEFILELIST_MP", LIST_VEHICLE_FILES},
        /* The favourites (MPLOBBY_FR_AND_BK, bookmarks.xml). */
        {"APP_SELBOX_MULTIPLAYER_BOOKMARK", LIST_MP_BOOKMARKS},
        {"APP_SELBOX_VEHICLETREELIST_MP", LIST_VEHICLE_TREE},
        /* Edit Grid (MP HOST MODIFY QUALIFICATION ORDER): its two panes. */
        {"APP_SELBOX_MULTIPLAYER_QUALORDER_LEFTPANE", LIST_QUAL_LEFT},
        {"APP_SELBOX_MULTIPLAYER_QUALORDER_RIGHTPANE", LIST_QUAL_RIGHT},
    };
    size_t i;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (str_eq(kind, map[i].kind)) {
            return map[i].list;
        }
    }
    return LIST_NONE;
}

static int is_profile_spin(const char *kind) {
    return strncmp(kind, "APP_SPINBOX_PROFILE_", 20) == 0 || strncmp(kind, "APP_DROPDOWNSPINBOX_", 20) == 0;
}

static int is_spinner(const char *kind) {
    const SettingDef *def;
    if (is_profile_spin(kind) || garage_is_spinner(kind)) {
        return 1;
    }
    /* RECORD REPLAYS is a toggle drawn as the page's other spinners. */
    def = strncmp(kind, "APP_SPINBOX_", 12) == 0 || str_eq(kind, "APP_TOGGLEBUTTON_REPLAY") ? settings_find(kind) : 0;
    return def && def->type != SET_SLIDER && def->type != SET_CHECK;
}

static int is_slider(const char *kind) {
    const SettingDef *def;
    if (garage_is_slider(kind)) {
        return 1;
    }
    def = strncmp(kind, "APP_SLIDER_", 11) == 0 ? settings_find(kind) : 0;
    return def && def->type == SET_SLIDER;
}

static int is_check(const char *kind) {
    const SettingDef *def = strncmp(kind, "APP_CHECKBOX_", 13) == 0 ? settings_find(kind) : 0;
    return def && def->type == SET_CHECK;
}

int apps_is_list(const char *kind) {
    return list_kind(kind) != LIST_NONE;
}

int apps_owns(const char *kind) {
    static const char *const kinds[] = {
        "APP_BUTTON_CAREER_BUYVEHICLE", "APP_BUTTON_CAREER_SELLVEHICLE", "APP_BUTTON_CAREER_BUYUPGRADE",
        "APP_BUTTON_CAREER_SELLUPGRADE", "APP_BUTTON_CAREER_INSTALLUPGRADE", "APP_TOGGLESHOWONLYOWNED",
        "APP_TEXTVALUE_CAREERCREDITS", "APP_TEXTVALUE_CARCLASS", "APP_TEXTVALUE_CURRENTTRACK",
        "APP_TEXTVALUE_GAMEMESSAGE", "APP_TEXTVALUE_PROFILENAME", "APP_BUTTON_CIRCUITSELECT", "APP_BUTTON_TOREALTIME",
        "APP_TEXTVALUE_SEASONSTATUS",
        "APP_TEXTVALUE_REPLAYCURRENTDRIVER", "APP_TEXTVALUE_CURRENTSESSION", "APP_TEXTVALUE_CURRENTSESSIONTIME",
        "APP_BUTTON_NEXTSESSION", "APP_BUTTON_FINISHSESSION", "APP_PICTURE_TRACKDEPENDENT",
        "APP_TEXT_RF_REPLAYTIME", "APP_TEXTVALUE_REPLAYSPEED", "APP_TEXTVALUE_REPLAYRPM", "APP_TEXTVALUE_REPLAYGEAR",
        "APP_TEXTVALUE_REPLAYLAPNUMBER", "APP_TEXTVALUE_REPLAYLAPTIME", "APP_TEXTVALUE_REPLAYSECTORNUMBER",
        "APP_TEXTVALUE_REPLAYSECTORTIME", "APP_TEXTVALUE_REPLAYUPGRADECODE", "APP_TEXTVALUE_INSTANTREPLAYSTATUS",
        "APP_TOGGLERELEVANTSETUPS", "APP_TEXTVALUE_WEATHERAMBIENTTEMP", "APP_TEXTVALUE_WEATHERTRACKTEMP",
        "APP_TEXTVALUE_WEATHERCURRENT", "APP_TEXTVALUE_WEATHERPROJECTED", "APP_TEXTVALUE_GRIDHEADINGTEAM", "APP_BUTTON_MULTIPLAYER_KICK",
        "APP_BUTTON_MULTIPLAYER_ADDAI", "APP_BUTTON_MULTIPLAYER_RESTART_RACE", "APP_BUTTON_MULTIPLAYER_RESTART_EVENT", "APP_TEXTVALUE_CONTROLCONFIGQUERY",
        "APP_TEXTVALUE_CONTROLCONFIGQUERYTWO", "APP_BUTTON_LOADCONTROLLER",
        "APP_TEXTVALUE_GAMEVERSION", "APP_PICTURE_GAMEICONDISPLAY", "APP_PICTURE_GAMEEXAMPLEDISPLAY",
        "APP_PICTURE_TEAMPARENTDIRECTORYDEPENDENT", "APP_PICTURE_TEAMTHEMEDDISPLAY", "APP_PICTURE_FLAGICONDISPLAY", "APP_PICTURE_TEAMTHEMEMAINBACKGROUND",
        "APP_ANIMATION_CREDITS", "APP_SELBOX_HELMETDESCRIPTION", "APP_BUTTON_RF_TIMELINE", "APP_BUTTON_RF_TIMELINE_POINTER",
        "APP_TOGGLEAUTOSCROLLCHATBOX",
        "APP_TEXTVALUE_MP_ENUM_STATUS", "APP_TEXTVALUE_MP_JOIN_FAILURE_MESSAGE", "APP_TEXTVALUES_MPINFO_DAMAGEMUL",
        "APP_TEXTVALUES_MPINFO_FLAGRULES", "APP_TEXTVALUES_MPINFO_TIME", "APP_TEXTVALUES_MPINFO_LAPS", "APP_TEXTVALUES_MPINFO_SESSION",
        "APP_TEXTVALUES_MPINFO_MODNAME",
    };
    size_t i;
    if (list_kind(kind) != LIST_NONE || is_spinner(kind) || is_slider(kind) || is_check(kind) || garage_owns(kind) ||
        strncmp(kind, "APP_PICTURE_TEST", 16) == 0 || strcasecmp(kind, "GENERIC_TEXT_BOX") == 0) {
        return 1;
    }
    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        if (str_eq(kind, kinds[i])) {
            return 1;
        }
    }
    return 0;
}

/* ---- upgrades of the selected vehicle ---- */

static void refresh_upgrades(void) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const char *path = car ? car->upgrades : "";
    if (str_eq(g_upgrades_for, path)) {
        return;
    }
    str_copy(g_upgrades_for, sizeof(g_upgrades_for), path);
    upgrades_load(path, &g_upgrades);
    g_up_type = -1;
    g_up_level = -1;
    memset(g_up_open, 0, sizeof(g_up_open));
    g_up_pkg_open = 0;
    g_up_prev_car[0] = 0;
    g_scroll[LIST_UPGRADES] = 0;
    g_scroll[LIST_DESC_UPGRADE] = 0;
}

/* ---- skins (spec_modeles_voiture 6.4.2) ---- */

/* The menu's one current skin (g_skin, defined above) is written to the player file's Player Livery when it changes, as the
   game keeps it there (dword_754FB0; the race's car takes it, sub_58B0A0). */
static void skin_to_plr(void) {
    char was[96];
    if (!g_player[0]) return;
    if (profile_get("Player Livery", was, sizeof(was)) && strcmp(was, g_skin) == 0) return;
    if (profile_set_text("Graphic Options", "Player Livery", g_skin)) profile_save();
}

/* After a change of car (sub_4789D0): the current skin stays when it is an entry's path (without case), else the entry
   whose path is the DefaultLivery (without case, extension included), else the first entry; "" without entries. */
static void skin_settle(const CatalogItem *car) {
    const SkinEntry *e;
    const char *def = content_field(car, "DefaultLivery");
    int n = content_skins(car, &e), i;
    for (i = 0; i < n; i++) {
        if (strcasecmp(e[i].path, g_skin) == 0) return;
    }
    for (i = 0; i < n; i++) {
        if (strcasecmp(e[i].path, def) == 0) {
            str_copy(g_skin, sizeof(g_skin), e[i].path);
            return;
        }
    }
    str_copy(g_skin, sizeof(g_skin), n > 0 ? e[0].path : "");
}

/* The selected car changed: a car of the career's garage gives its Skin= (sub_4CB7B0), then the skin is settled and
   becomes the imposed name of the car's next load. The skin list is made here the first time (content_skins). */
static void skin_follow(const CatalogItem *car) {
    const OwnedVehicle *owned;
    if (!car || car->path == g_skin_car) return;
    g_skin_car = car->path;
    owned = career_owned(&g_career, car->path);
    if (owned) str_copy(g_skin, sizeof(g_skin), owned->skin);
    skin_settle(car);
    skin_to_plr();
    spin_set_skin(g_skin);
    g_scroll[LIST_SKINS] = 0;
    g_scroll[LIST_DESC_SKIN] = 0;
    g_refill[LIST_SKINS] = 1;
}

/* A line of the skin list picked (sub_4D57C0): it is the current skin, and the car's Skin= when the career owns the
   car; the showroom car takes it at once, without a reload. */
static void skin_pick(int index) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const SkinEntry *e;
    OwnedVehicle *owned;
    int n = car ? content_skins(car, &e) : 0;
    if (index < 0 || index >= n) return;
    str_copy(g_skin, sizeof(g_skin), e[index].path);
    skin_to_plr();
    owned = career_owned(&g_career, car->path);
    if (owned) {
        str_copy(owned->skin, sizeof(owned->skin), g_skin);
        career_save(&g_career);
    }
    spin_set_skin(g_skin);
    spin_skin_refresh();
    g_scroll[LIST_DESC_SKIN] = 0;
}

/* Test word "skin=NAME" (port tool): the selected car's skin whose file name (without its folder and extension) is NAME,
   picked as a line of the list is; 0 when the car has none of that name. */
int apps_test_skin(const char *name) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const SkinEntry *e;
    int n = car ? content_skins(car, &e) : 0, k;
    for (k = 0; k < n; k++) {
        const char *b = e[k].path, *q;
        size_t len;
        for (q = e[k].path; *q; q++) {
            if (*q == '\\' || *q == '/') b = q + 1;
        }
        len = strcspn(b, ".");
        if (len == strlen(name) && strncasecmp(b, name, len) == 0) {
            skin_pick(k);
            return 1;
        }
    }
    return 0;
}

/* ---- .uit templates ---- */

static const char *template_text(const char *name) {
    int i;
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    for (i = 0; i < g_template_count; i++) {
        if (strcasecmp(g_templates[i].name, name) == 0) {
            return g_templates[i].text;
        }
    }
    if (g_template_count >= TEMPLATES || !find_ci(g_ui_dir, name, path, sizeof(path)) || !read_file(path, &data, &size)) {
        return 0;
    }
    str_copy(g_templates[g_template_count].name, sizeof(g_templates[0].name), name);
    g_templates[g_template_count].text = (char *)data;
    return g_templates[g_template_count++].text;
}

/* The vehicle sheet's odometer (sub_4EAA70): with Speed Units KPH, km and tenths of the metres; else the metres x
   0.6213711922373339 rounded (thousandths of a mile), miles and tenths; "%s.%d %s", the whole part with the game's
   separators, the unit through the dictionary. */
static void odometer_text(int meters, char *out, size_t cap) {
    char whole[24];
    unsigned m = (unsigned)meters, v;
    const char *unit;
    if (settings_value("Speed Units", 1) > 0.5f) {
        v = m;
        unit = lang_tr("km");
    } else {
        v = (unsigned)lrint((double)m * 0.6213711922373339);
        unit = lang_tr("miles");
    }
    money_text((int)(v / 1000), whole, sizeof(whole));
    snprintf(out, cap, "%s.%u %s", whole, v % 1000 / 100, unit);
}

/* <power>, <torque> and <mass> of the vehicle sheet when the VEH gives no such key (sub_4EAA70): the figures of the car
   with its installed upgrades when owned, else without (phys_sheet; kept until the car or its upgrades change), in the
   player file's Measurement Units (0 metric: kW, Nm, kg; 1 imperial: hp = kW x 1.3405, ft-lbs = Nm x 0.737562149,
   lbs = kg x 2.205375732), each value and the engine speed (rpm) cut to an integer with the thousands' commas:
   "<power> <unit> @ <rpm> RPM", "<torque> <unit> @ <rpm> RPM", "<mass> <unit>"; "N/A" when the HDV cannot be read. */
/* The sheet's figures of a car: with its installed upgrades when owned, else without (phys_sheet), kept until the car or
   its upgrades change. */
static const PhysSheet *car_sheet(const CatalogItem *car) {
    static char key[PATH_CAP + 128];
    static PhysSheet sheet;
    char now[PATH_CAP + 128];
    const OwnedVehicle *owned = career_owned(&g_career, car->path);
    const char *types[UPG_TYPES];
    int levels[UPG_TYPES], n = 0, i;
    size_t len;
    len = (size_t)snprintf(now, sizeof(now), "%s|", car->path);
    for (i = 0; owned && i < owned->upgrade_count && n < UPG_TYPES; i++) {
        types[n] = owned->upgrades[i].type;
        levels[n++] = owned->upgrades[i].installed;
        if (len < sizeof(now)) len += (size_t)snprintf(now + len, sizeof(now) - len, "%d,", owned->upgrades[i].installed);
    }
    if (strcmp(now, key) != 0) {
        str_copy(key, sizeof(key), now);
        phys_sheet(car->path, types, levels, n, &sheet);
    }
    return &sheet;
}

static void sheet_value(const char *token, const CatalogItem *car, char *out, size_t cap) {
    const PhysSheet *ps = car_sheet(car);
    PhysSheet sheet = *ps;
    char v[32], at[32];
    int imperial = settings_value("Measurement Units", 0.0f) == 1.0f;
    if (!sheet.ok) {
        str_copy(out, cap, lang_tr("N/A"));
    } else if (strcasecmp(token, "mass") == 0) {
        money_text((int)(imperial ? (double)sheet.mass * 2.205375731937313 : (double)sheet.mass), v, sizeof(v));
        snprintf(out, cap, "%s %s", v, lang_tr(imperial ? "lbs" : "kg"));
    } else {
        int power = strcasecmp(token, "power") == 0;
        double x = power ? sheet.power * 0.001 * (imperial ? 1.3405 : 1.0) : sheet.torque * (imperial ? 0.737562149320459 : 1.0);
        money_text((int)x, v, sizeof(v));
        money_text((int)((power ? sheet.power_at : sheet.torque_at) * 9.549296585513721), at, sizeof(at));
        snprintf(out, cap, "%s %s @ %s %s", v, lang_tr(power ? (imperial ? "hp" : "kW") : (imperial ? "ft-lbs" : "Nm")), at, lang_tr("RPM"));
    }
}

static void template_value(const char *token, const CatalogItem *item, int is_track, char *out, size_t cap) {
    const Rfm *rfm = current_rfm();
    out[0] = 0;
    if (strcasecmp(token, "Mod Name") == 0) {
        str_copy(out, cap, rfm ? rfm->name : "");
    } else if (strcasecmp(token, "Max Opponents") == 0) {
        snprintf(out, cap, "%d", rfm ? rfm->max_opponents : 0);
    } else if (strcasecmp(token, "StartingMoney") == 0) {
        money_text(rfm ? rfm->starting_money : 0, out, cap);
    } else if (!is_track && item && (strcasecmp(token, "odometer") == 0 || strcasecmp(token, "moneyspent") == 0 || strcasecmp(token, "sellingprice") == 0)) {
        const OwnedVehicle *owned = career_owned(&g_career, item->path);
        if (!owned) {
            str_copy(out, cap, lang_tr("N/A")); /* sub_4EAA70 */
        } else if (strcasecmp(token, "odometer") == 0) {
            odometer_text(owned->meters_driven, out, cap);
        } else if (strcasecmp(token, "moneyspent") == 0) {
            money_text(owned->money_spent, out, cap);
        } else {
            refresh_upgrades();
            money_text(career_selling_price(owned, item->base_price, &g_upgrades), out, cap);
        }
    } else if (item) {
        str_copy(out, cap, content_field(item, token));
        if (!out[0] && !is_track && (strcasecmp(token, "power") == 0 || strcasecmp(token, "torque") == 0 || strcasecmp(token, "mass") == 0)) {
            sheet_value(token, item, out, cap);
        }
    }
}

static void expand_template(const char *name, const CatalogItem *item, int is_track, char *out, size_t cap) {
    const char *tpl = template_text(name);
    size_t n = 0;
    const char *p;
    out[0] = 0;
    if (!tpl) {
        return;
    }
    for (p = tpl; *p && n + 1 < cap; p++) {
        if (*p == '<') {
            const char *end = strchr(p, '>');
            if (end && end - p < 40) {
                char token[48];
                char value[96];
                size_t len = (size_t)(end - p - 1);
                memcpy(token, p + 1, len);
                token[len] = 0;
                template_value(str_trim(token), item, is_track, value, sizeof(value));
                str_copy(out + n, cap - n, value);
                n += strlen(out + n);
                p = end;
                continue;
            }
        }
        if (*p != '\r') {
            out[n++] = *p;
        }
    }
    out[n] = 0;
}

/* ---- row models ---- */

static void rows_reset(void) {
    g_row_count = 0;
    g_row_used = 0;
}

/* Rows and their texts grow with the list (a series lists all its cars); the arrays are kept for the next build. */
static Row *push_row(const char *text, int type, int depth, int id) {
    Row *row;
    size_t n = strlen(text ? text : "") + 1;
    if (g_row_count >= g_row_cap) {
        g_row_cap = g_row_cap ? g_row_cap * 2 : 256;
        g_rows = xrealloc(g_rows, (size_t)g_row_cap * sizeof(Row));
    }
    if (g_row_used + n > g_row_chars_cap) {
        g_row_chars_cap = g_row_chars_cap ? g_row_chars_cap * 2 : 8192;
        while (g_row_chars_cap < g_row_used + n) g_row_chars_cap *= 2;
        g_row_chars = xrealloc(g_row_chars, g_row_chars_cap);
    }
    row = &g_rows[g_row_count++];
    memset(row, 0, sizeof(*row));
    memcpy(g_row_chars + g_row_used, text ? text : "", n);
    row->text_at = (int)g_row_used;
    g_row_used += n;
    row->type = (char)type;
    row->depth = (short)depth;
    row->id = id;
    return row;
}

static void push_wrapped(const char *font, const char *text, int width) {
    const char *p = text;
    while (*p) {
        char line[160];
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = 0;
        {
            char *s = line;
            if (!s[0]) {
                push_row("", ROW_PLAIN, 0, -1);
            }
            while (*s) {
                int fit = ui_text_fit(font, s, (float)width);
                char piece[160];
                if (fit <= 0) fit = 1;
                if (s[fit]) {
                    int cut = fit;
                    while (cut > 0 && s[cut] != ' ') cut--;
                    if (cut > fit / 3) fit = cut;
                }
                memcpy(piece, s, (size_t)fit);
                piece[fit] = 0;
                push_row(str_trim(piece), ROW_PLAIN, 0, -1);
                s += fit;
                while (*s == ' ') s++;
            }
        }
        p += len;
        if (*p == '\n') p++;
    }
}

/* ---- the session's chat box (APP_SELBOX_MULTIPLAYERCHAT; spec_petits_systemes 2) ----
   Every line of the chat (sub_4BD200) goes to every chat box with its colour; each box wraps it to its width
   (sub_508DE0) and chooses its last row (sub_504F80); with Autoscroll (dword_74FC68, on at the start) the box shows that
   row, without it the box keeps its first row shown. The lines stay for the run. */
typedef struct ChatLine {
    char text[128];
    unsigned color; /* ARGB of the game, 0 the font's */
} ChatLine;
static ChatLine *g_chat;
static int g_chat_n, g_chat_cap;
static int g_chat_auto = 1;
static int g_chat_pick = -1; /* the row chosen, -1 the last */
static unsigned g_chat_gen;

void apps_chat_add(const char *line, unsigned argb) {
    if (!line || !line[0]) return;
    if (g_chat_n == g_chat_cap) {
        g_chat_cap = g_chat_cap ? g_chat_cap * 2 : 64;
        g_chat = xrealloc(g_chat, (size_t)g_chat_cap * sizeof(ChatLine));
    }
    str_copy(g_chat[g_chat_n].text, sizeof(g_chat[0].text), line);
    g_chat[g_chat_n].color = argb;
    g_chat_n++;
    g_chat_pick = -1;
    g_chat_gen++;
    /* Autoscroll: the last row shown (sub_504F80 with the flag); without it, the first row shown stays. */
    if (g_chat_auto) g_refill[LIST_CHAT] = 1;
}

/* A row of the chat with its colour (the game's ARGB into the port's). */
static void chat_row(const char *text, unsigned argb) {
    Row *row = push_row(text, ROW_LEAF, 0, g_row_count);
    if (row && argb) row->color = RGBA8((argb >> 16) & 255, (argb >> 8) & 255, argb & 255, (argb >> 24) & 255);
}

/* A line wrapped as sub_508DE0 does: while what is left is wider than the box, a piece of it (255 characters at most)
   loses characters from its end, on the first pieces up to and with a space (a word at a time), until it fits; a piece
   left empty (one word wider than the box) makes the rest break at any character; the spaces after a piece are skipped. */
static void chat_wrap(const char *font, int width, const char *text, unsigned argb) {
    char buf[700], piece[256];
    const char *p = buf;
    int words = 1;
    str_copy(buf, sizeof(buf), text);
    while (*p && ui_text_width(font, p) > (float)width) {
        size_t n = strlen(p) < 255 ? strlen(p) : 255;
        memcpy(piece, p, n);
        piece[n] = 0;
        while (piece[0] && ui_text_width(font, piece) > (float)width) {
            size_t m = strlen(piece);
            int stop = 0;
            while (!stop && m > 0) {
                char c = piece[m - 1];
                piece[--m] = 0;
                if (c == ' ' || !words) stop = 1;
            }
        }
        if (!piece[0]) {
            if (!words) {
                /* Narrower than one character: that character alone (the game would stop there). */
                piece[0] = *p;
                piece[1] = 0;
            }
            words = 0;
        }
        if (piece[0]) chat_row(piece, argb);
        p += strlen(piece);
        while (*p == ' ') p++;
    }
    if (*p) chat_row(p, argb);
}

/* The chat box's text at Enter (TEXTINPUT_MULTI_CHATINPUT, sub_4C3BB0): first the career's three words, then the line sent
   to the chat, which outside a network only Autocalibrate AI Mode's learning takes (race_chat_typed). */
static int has_word_ci(const char *text, const char *word) {
    size_t n = strlen(word), i;
    for (i = 0; text[i]; i++) {
        if (strncasecmp(text + i, word, n) == 0) return 1;
    }
    return 0;
}

/* The career's three words (sub_4C3BB0: compared letter by letter, the whole text): ISI_SKIDMORE adds a third of the
   credits plus 5 (at least 1), ISI_SKENDERBEU a quarter of the experience plus 10 (at least 1), ISI_BABYFACTORY 2 000 000
   000 of both (each held to the largest integer) and buys every vehicle of the mod whose classes name neither AI_ONLY
   nor PACECAR (without case, sub_60DBF0; sub_474570, the career's purchase). 1 when the text was one. */
static int chat_cheat(const char *t) {
    int k;
    if (str_eq(t, "ISI_SKIDMORE")) {
        int n = g_career.money / 3 + 5;
        career_add_money(&g_career, n < 1 ? 1 : n);
    } else if (str_eq(t, "ISI_SKENDERBEU")) {
        int n = g_career.experience / 4 + 10;
        career_add_exp(&g_career, n < 1 ? 1 : n);
    } else if (str_eq(t, "ISI_BABYFACTORY")) {
        char msg[96];
        career_add_money(&g_career, 2000000000);
        career_add_exp(&g_career, 2000000000);
        for (k = 0; g_cat && k < g_cat->vehicle_count; k++) {
            const CatalogItem *c = &g_cat->vehicles[k];
            if (has_word_ci(c->classes, "AI_ONLY") || has_word_ci(c->classes, "PACECAR") || !deal_for(c)) continue;
            career_buy_vehicle(&g_career, deal_for(c), msg, sizeof(msg));
        }
    } else {
        return 0;
    }
    g_career_gen++;
    return 1;
}

static int text_enter(const char *kind, const char *text) {
    int cheat;
    if (!str_eq(kind, "TEXTINPUT_MULTI_CHATINPUT")) return 0;
    cheat = chat_cheat(text);
    (void)cheat; /* the game sends a word too while learning; with a network only when it is no word */
    if (text[0]) race_chat_typed(text);
    return 1;
}

static int team_owned(int row) {
    int first, end, i;
    if (!content_team_range(g_cat, row, &first, &end)) {
        return 0;
    }
    for (i = first; i < end; i++) {
        if (career_owned(&g_career, g_cat->vehicles[g_cat->visible[i]].path)) {
            return 1;
        }
    }
    return 0;
}

/* ~MP Used Cars (protocol 19; docs/MULTIPLAYER.md, "The cars in use"): on CLIENT TEAM SELECT, a car of the joined
   server's series that another driver has there (his name in name), from the cars in use its server says. */
static int mp_used(const CatalogItem *c, char *name, size_t cap) {
    const char *b, *p;
    if (!g_mp_team || !c || !c->path) return 0;
    for (b = p = c->path; *p; p++) {
        if (*p == '/' || *p == '\\') b = p + 1;
    }
    return net_used_car(b, name, cap);
}

/* The refusal of a car in use, on the page's message line (the game's line of its refusals, APP_TEXTVALUE_GAMEMESSAGE). */
static void mp_used_message(const char *name) {
    if (name && name[0]) snprintf(g_msg, sizeof(g_msg), port_tr("%s drives this vehicle on this server: choose another one."), name);
    else str_copy(g_msg, sizeof(g_msg), port_tr("This vehicle is already in use on this server: choose another one."));
}

/* A team row whose every car is another driver's (its first free car otherwise, -1 none). */
static int mp_used_free(int row) {
    int first, end, k;
    if (!g_mp_team || !content_team_range(g_cat, row, &first, &end)) return 0;
    for (k = first; k < end; k++) {
        if (!mp_used(&g_cat->vehicles[g_cat->visible[k]], 0, 0)) return k - first;
    }
    return -1;
}

/* The vehicle list's colour of a car in use (a line not chosen nor under the pointer: those keep their fonts' colours). */
#define MP_USED_COLOR RGBA8(200, 40, 40, 255)

static void build_vehicle_tree(int all) {
    int hide_depth = -1;
    int i;
    for (i = 0; i < g_cat->row_count; i++) {
        const TreeRow *tr = &g_cat->rows[i];
        Row *row;
        if (!all && hide_depth >= 0 && tr->depth > hide_depth) {
            continue;
        }
        hide_depth = -1;
        row = push_row(tr->text, tr->team_first >= 0 ? ROW_LEAF : ROW_FOLDER, tr->depth, i);
        if (!row) {
            break;
        }
        if (row->type == ROW_FOLDER) {
            row->open = (char)tree_open()[i];
            if (!row->open) {
                hide_depth = tr->depth;
            }
        } else {
            row->owned = (char)team_owned(i);
            row->selected = (char)(i == g_cat->row_pick);
            if (mp_used_free(i) < 0) row->color = MP_USED_COLOR;
        }
    }
}

static void build_track_tree(int all) {
    int hide_depth = -1;
    int i;
    for (i = 0; i < g_cat->track_row_count; i++) {
        const TreeRow *tr = &g_cat->track_rows[i];
        Row *row;
        if (!all && hide_depth >= 0 && tr->depth > hide_depth) {
            continue;
        }
        hide_depth = -1;
        row = push_row(tr->text, tr->team_first >= 0 ? ROW_LEAF : ROW_FOLDER, tr->depth, i);
        if (!row) {
            break;
        }
        if (row->type == ROW_FOLDER) {
            row->open = (char)track_open()[i];
            if (!row->open) {
                hide_depth = tr->depth;
            }
        } else {
            row->selected = (char)(tr->team_first == g_cat->track_pick);
        }
    }
}

/* The showroom's levels set again from the car's installed ones (sub_4E86D0: the owned car's list, else every type at 0),
   when the car changes or force. */
static void up_prev_sync(const CatalogItem *car, int force) {
    const OwnedVehicle *owned;
    int t;
    refresh_upgrades();
    if (!car || (!force && str_eq(g_up_prev_car, car->path))) return;
    str_copy(g_up_prev_car, sizeof(g_up_prev_car), car->path);
    owned = career_owned(&g_career, car->path);
    for (t = 0; t < UPG_TYPES; t++) g_up_prev[t] = t < g_upgrades.type_count ? career_level_installed(owned, g_upgrades.types[t].name) : 0;
}

/* A tree line's state (near 0x4D3D80): 2 installed, 1 owned, 0 none (none for a car not owned); star: shown with it. */
static void up_row_text(char *out, size_t cap, const char *name, int state, int star) {
    static const char *const sfx[3] = {"", " (owned)", " (installed)"};
    snprintf(out, cap, "%s%s%s", name, sfx[state], star ? " *" : "");
}

static void build_upgrades(int all) {
    const OwnedVehicle *owned;
    const CatalogItem *car = content_selected_vehicle(g_cat);
    int t, l;
    refresh_upgrades();
    up_prev_sync(car, 0);
    owned = car ? career_owned(&g_career, car->path) : 0;
    if (g_upgrades.packages) {
        /* "CLASS PACKAGES" first, a class a line (sub_4E7650): installed when every type has its class level installed,
           owned when every type owns it, starred when the showroom shows each type at it. */
        Row *row = push_row(lang_tr("CLASS PACKAGES"), ROW_FOLDER, 0, UP_ROW_PKG);
        if (!row) return;
        row->open = (char)g_up_pkg_open;
        for (l = 0; (g_up_pkg_open || all) && l < g_upgrades.class_count; l++) {
            char text[96];
            int state = owned ? 2 : 0, star = 1;
            for (t = 0; t < g_upgrades.type_count; t++) {
                const char *name = g_upgrades.types[t].name;
                int lv = upgrades_class_level(&g_upgrades, l, name);
                if (g_up_prev[t] != lv) star = 0;
                if (!owned || !career_level_owned(owned, name, lv)) state = 0;
                else if (career_level_installed(owned, name) != lv && state > 1) state = 1;
            }
            up_row_text(text, sizeof(text), g_upgrades.classes[l].name, state, star);
            row = push_row(text, ROW_LEAF, 1, UP_ROW_PKG + 1 + l);
            if (!row) return;
            row->owned = (char)(state > 0);
            row->selected = (char)(g_up_type == UP_PKG && l == g_up_level);
        }
    }
    for (t = 0; t < g_upgrades.type_count; t++) {
        const UpgradeType *type = &g_upgrades.types[t];
        Row *row = push_row(type->name, ROW_FOLDER, 0, t * UPG_LEVELS);
        if (!row) {
            return;
        }
        row->open = (char)g_up_open[t];
        if (!row->open && !all) {
            continue;
        }
        for (l = 0; l < type->level_count; l++) {
            char text[96];
            /* Suffixes for an owned vehicle only; " *" for the level the showroom shows the car with. */
            int installed = owned && career_level_installed(owned, type->name) == l;
            int have = owned && career_level_owned(owned, type->name, l);
            up_row_text(text, sizeof(text), type->levels[l].name, installed ? 2 : have ? 1 : 0, g_up_prev[t] == l);
            row = push_row(text, ROW_LEAF, 1, t * UPG_LEVELS + l);
            if (!row) {
                return;
            }
            row->owned = (char)(installed || have);
            row->selected = (char)(t == g_up_type && l == g_up_level);
        }
    }
}

/* ---- lists made from the career (made again when g_career_gen changes, never each frame) ---- */

/* The catalogue item of each owned vehicle of the career ([VEHICLE] File=, relative to the game folder), 0 when the
   vehicle is not installed. The career's list has no bound: these lists grow with it and never shrink (an index of
   the last update stays inside them). */
static const CatalogItem **g_owned_item;
static int g_owned_cap;
static unsigned g_owned_gen;

/* Room for n entries in a list of the owned vehicles (grown, never shrunk). */
static void *owned_room(void *list, int *cap, int n, size_t size) {
    if (n <= *cap) return list;
    while (*cap < n) *cap = *cap ? *cap * 2 : 64;
    return xrealloc(list, (size_t)*cap * size);
}

static void owned_items_update(void) {
    int v, i;
    if (g_owned_gen == g_career_gen) return;
    g_owned_gen = g_career_gen;
    g_owned_item = owned_room(g_owned_item, &g_owned_cap, g_career.vehicle_count, sizeof(*g_owned_item));
    for (v = 0; v < g_career.vehicle_count; v++) {
        char path[PATH_CAP];
        const char *base = g_career.vehicles[v].file, *s;
        size_t stem_n;
        g_owned_item[v] = 0;
        career_full_path(&g_career, g_career.vehicles[v].file, path, sizeof(path));
        /* The file's name first (the catalogue's stem, a quick no), then the whole path. */
        for (s = base; *s; s++) {
            if (*s == '/' || *s == '\\') base = s + 1;
        }
        stem_n = strlen(base);
        if (stem_n > 4 && strcasecmp(base + stem_n - 4, ".veh") == 0) stem_n -= 4;
        for (i = 0; g_cat && i < g_cat->vehicle_count && !g_owned_item[v]; i++) {
            const CatalogItem *c = &g_cat->vehicles[i];
            if (strncasecmp(c->stem, base, stem_n) || c->stem[stem_n]) continue;
            if (strcasecmp(c->path, path) == 0) g_owned_item[v] = c;
        }
    }
}

/* An owned vehicle that a season's Vehicle Filter takes (sub_4EC320, M): the season's list of vehicles. */
static int season_takes(const RfmSeason *s, const CatalogItem *car) {
    return car && rfm_filter_match(s->vehicle_filter[0] ? s->vehicle_filter : "*", car->classes);
}

/* The season list (sub_4EC820): In Progress (a season of that name running, status 2), else Locked (experience under
   MinExperience), else Insufficient Funds (credits under EntryFee), else Available (an owned vehicle the season takes),
   else Need A Vehicle. Only In Progress and Available can be picked. */
enum { SEASON_IN_PROGRESS, SEASON_AVAILABLE, SEASON_LOCKED, SEASON_FUNDS, SEASON_NEED };
static unsigned char g_season_state[RFM_SEASONS];
static unsigned g_season_state_gen;
static int g_season_state_rfm = -2;

static void season_states_update(void) {
    const Rfm *rfm = current_rfm();
    int i, v;
    if (g_season_state_gen == g_career_gen && g_season_state_rfm == g_rfm) return;
    g_season_state_gen = g_career_gen;
    g_season_state_rfm = g_rfm;
    owned_items_update();
    for (i = 0; rfm && i < rfm->season_count; i++) {
        const RfmSeason *s = &rfm->seasons[i];
        int fits = 0;
        for (v = 0; v < g_career.vehicle_count && !fits; v++) fits = season_takes(s, g_owned_item[v]);
        if (career_season_index(&g_career, s->name, 2) >= 0) g_season_state[i] = SEASON_IN_PROGRESS;
        else if (g_career.experience < s->min_experience) g_season_state[i] = SEASON_LOCKED;
        else if (g_career.money < s->entry_fee) g_season_state[i] = SEASON_FUNDS;
        else if (fits) g_season_state[i] = SEASON_AVAILABLE;
        else g_season_state[i] = SEASON_NEED;
    }
}

static int season_pickable(int i) {
    const Rfm *rfm = current_rfm();
    if (!rfm || i < 0 || i >= rfm->season_count) return 0;
    season_states_update();
    return g_season_state[i] == SEASON_IN_PROGRESS || g_season_state[i] == SEASON_AVAILABLE;
}

/* CAREER_VEHICLE_SELECT: the owned vehicles the picked season takes. */
static int *g_sv_index; /* career vehicle index (grown with the career's list, never shrunk) */
static int g_sv_count, g_sv_cap;
static unsigned g_sv_gen;
static int g_sv_season = -2;

static void season_vehicles_update(void) {
    const Rfm *rfm = current_rfm();
    int v;
    if (g_sv_gen == g_career_gen && g_sv_season == g_season) return;
    g_sv_gen = g_career_gen;
    g_sv_season = g_season;
    g_sv_count = 0;
    owned_items_update();
    if (!rfm || g_season < 0 || g_season >= rfm->season_count) return;
    g_sv_index = owned_room(g_sv_index, &g_sv_cap, g_career.vehicle_count, sizeof(*g_sv_index));
    for (v = 0; v < g_career.vehicle_count; v++) {
        if (season_takes(&rfm->seasons[g_season], g_owned_item[v])) g_sv_index[g_sv_count++] = v;
    }
}

/* The vehicle of the season list that CONTINUE keeps: the one selected in the menu when the list has it, else the
   first. -1 when the list is empty. */
static int season_vehicle_pick(void) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    int k;
    season_vehicles_update();
    for (k = 0; k < g_sv_count; k++) {
        if (g_owned_item[g_sv_index[k]] == car) return k;
    }
    return g_sv_count > 0 ? 0 : -1;
}

/* Entering CAREER_VEHICLE_SELECT: the season's vehicle shown, the menu's car when the list has it, else the first. */
static void season_vehicle_show(void) {
    int k = season_vehicle_pick();
    if (k >= 0 && content_selected_vehicle(g_cat) != g_owned_item[g_sv_index[k]] &&
        content_select_vehicle(g_cat, g_owned_item[g_sv_index[k]]->path)) {
        open_ancestors(g_cat->row_pick);
        remember_vehicle();
    }
}

/* A vehicle record's description (the record's +504, sub_47D9D0; spec_carriere 4.3): the VEH's Description, without
   one "#" + Number (4 characters at most) + a space + Team (50 at most). The vehicle list and the profile's vehicle box
   show it (the opponents' draw sorts by it). */
static void veh_description(const CatalogItem *car, char *out, size_t cap) {
    const char *d = content_field(car, "Description");
    if (d[0]) str_copy(out, cap, d);
    else snprintf(out, cap, "#%.4s %.50s", content_field(car, "Number"), content_field(car, "Team"));
}

/* BASICPROFILEPAGE's statistics (sub_4CDBF0): for each track of the career's [PLAYERTRACKSTAT], "Circuit: <name>", a
   header with the first column empty, a row per ClassRecord ("* OVERALL *" for "*"; laps with thousands separators;
   times m:ss.sss, "-:--.---" when none), an empty row between tracks. Rows tab separated, '\n' between rows. */
static char *g_stats;
static size_t g_stats_len, g_stats_cap;
static unsigned g_stats_gen;

static void stats_add(const char *row) {
    size_t n = strlen(row);
    if (g_stats_len + n + 2 > g_stats_cap) {
        g_stats_cap = (g_stats_len + n + 2) * 2;
        g_stats = xrealloc(g_stats, g_stats_cap);
    }
    memcpy(g_stats + g_stats_len, row, n);
    g_stats_len += n;
    g_stats[g_stats_len++] = '\n';
    g_stats[g_stats_len] = 0;
}

static void lap_time_text(float t, char *out, size_t cap) {
    if (t <= 0.0f) {
        str_copy(out, cap, "-:--.---");
    } else {
        int m = (int)(t / 60.0f);
        snprintf(out, cap, "%d:%06.3f", m, t - (float)m * 60.0f);
    }
}

static void money_text(int value, char *out, size_t cap);

static void stats_cb(void *ctx, const char *track, const CareerClassRecord *rec) {
    char row[256], laps[24], best[16], qual[16], race[16];
    int *tracks = ctx;
    if (!rec) {
        const char *shown = track;
        int i;
        if ((*tracks)++ > 0) stats_add("");
        /* The track's name as the page shows it (sub_4CDBF0 through sub_476CD0 on the rFm's tracks): the SettingsFolder
           of the mod's GDB block of that name (without case), else its TrackName, else the career's name as written.
           Real game, 21 November 2026: BRIANZA_JR shows "Brianza_JR", JACKSONVILLE500 "Jacksonville". M: the block is
           found by the GDB's file name (the installed GDBs' blocks are named after their files). */
        for (i = 0; g_cat && i < g_cat->visible_track_count; i++) {
            const CatalogItem *t = &g_cat->tracks[g_cat->visible_tracks[i]];
            if (strcasecmp(t->stem, track) == 0) {
                const char *f = content_field(t, "SettingsFolder");
                shown = f[0] ? f : content_field(t, "TrackName")[0] ? content_field(t, "TrackName") : track;
                break;
            }
        }
        /* "Circuit:" and each heading through the dictionary (sub_4CDBF0). */
        snprintf(row, sizeof(row), "%s %s", lang_tr("Circuit:"), shown);
        stats_add(row);
        snprintf(row, sizeof(row), "\t-%s-\t-%s-\t-%s-\t-%s-\t-%s-", lang_tr("Class"), lang_tr("Laps"), lang_tr("Best"), lang_tr("Qualifying"),
                 lang_tr("Race"));
        stats_add(row);
        return;
    }
    money_text(rec->laps, laps, sizeof(laps));
    lap_time_text(rec->best, best, sizeof(best));
    lap_time_text(rec->qual, qual, sizeof(qual));
    lap_time_text(rec->race, race, sizeof(race));
    snprintf(row, sizeof(row), "\t%s\t%s\t%s\t%s\t%s", strcmp(rec->cls, "*") == 0 ? lang_tr("* OVERALL *") : rec->cls, laps, best, qual, race);
    stats_add(row);
}

static const char *stats_text(void) {
    if (g_stats_gen != g_career_gen || !g_stats) {
        int tracks = 0;
        g_stats_gen = g_career_gen;
        g_stats_len = 0;
        stats_add("");
        g_stats_len = 0;
        g_stats[0] = 0;
        career_track_stats(&g_career, stats_cb, &tracks);
    }
    return g_stats;
}

/* ---- opponents (spec_menus_avant_piste 6.3) ----
   The classes of OPPONENT INFORMATION: every class of the vehicles the rFm admits (its Vehicle Filter, under
   VehiclesDir, AI_ONLY cars included: they race as opponents), in the order the catalogue meets them; the flags AI_ONLY
   and NO_AI are not classes (M: the content of the game's table, dword_9D4344, is not established). A class is ticked
   when the career's SinglePlayerFilter lists it; a tick or Select All / None / Invert writes the filter again
   ("|class|class", the classes ticked in table order) with the career. */
#define OPP_CLASSES 256
static char (*g_opp_name)[48];
static unsigned char g_opp_on[OPP_CLASSES];
static int g_opp_count;
static int g_opp_filter_pick;
static int g_opp_list_pick;
static int g_pool_valid;
static unsigned g_pool_gen;
static int g_pool_mode = -1;
static char g_pool_filter[600];

static int opp_flag(const char *token) {
    return !token[0] || strcasecmp(token, "AI_ONLY") == 0 || strcasecmp(token, "NO_AI") == 0 || strcasecmp(token, "*") == 0;
}

static void opp_add_class(const char *token) {
    int i;
    if (opp_flag(token) || strlen(token) >= 48 || g_opp_count >= OPP_CLASSES) {
        return;
    }
    for (i = 0; i < g_opp_count; i++) {
        if (strcasecmp(g_opp_name[i], token) == 0) {
            return;
        }
    }
    str_copy(g_opp_name[g_opp_count], sizeof(g_opp_name[0]), token);
    g_opp_on[g_opp_count] = 0;
    g_opp_count++;
}

static void opp_each_token(const char *classes, void (*fn)(const char *token, void *ctx), void *ctx) {
    char buf[256];
    char *p;
    str_copy(buf, sizeof(buf), classes ? classes : "");
    for (p = buf; *p;) {
        char *start;
        while (*p == ' ' || *p == '\t' || *p == ',' || *p == '|') p++;
        if (!*p) break;
        start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != '|') p++;
        if (*p) *p++ = 0;
        fn(start, ctx);
    }
}

static void add_class_cb(const char *token, void *ctx) {
    (void)ctx;
    opp_add_class(token);
}

static int class_listed(const char *classes, const char *token) {
    char buf[256];
    char *p;
    str_copy(buf, sizeof(buf), classes ? classes : "");
    for (p = buf; *p;) {
        char *start;
        while (*p == ' ' || *p == '\t' || *p == ',' || *p == '|' || *p == '&' || *p == '!') p++;
        if (!*p) break;
        start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != '|' && *p != '&' && *p != '!') p++;
        if (*p) *p++ = 0;
        if (strcasecmp(start, token) == 0) return 1;
    }
    return 0;
}

/* A vehicle the current rFm admits: one its scan accepted (under VehiclesDir, its Vehicle Filter, its references found,
   spec_shared 1.1.6), AI_ONLY cars included. */
static int rfm_admits(const CatalogItem *car) {
    return content_vehicle_accepted(car);
}

/* The class table of the rFm, made when the rFm changes (open_mod). */
static void classes_build(void) {
    int i;
    if (!g_opp_name) g_opp_name = xmalloc(OPP_CLASSES * sizeof(*g_opp_name));
    g_opp_count = 0;
    g_opp_filter_pick = 0;
    g_opp_list_pick = 0;
    g_pool_valid = 0;
    for (i = 0; g_cat && i < g_cat->vehicle_count; i++) {
        if (rfm_admits(&g_cat->vehicles[i])) opp_each_token(g_cat->vehicles[i].classes, add_class_cb, 0);
    }
}

/* Every class of the table, as Select All writes the filter. */
static void classes_all(char *out, size_t cap) {
    size_t n = 0;
    int i;
    out[0] = 0;
    for (i = 0; i < g_opp_count && n + strlen(g_opp_name[i]) + 2 < cap; i++) {
        n += (size_t)snprintf(out + n, cap - n, "|%s", g_opp_name[i]);
    }
}

/* The single player modes' opponents' filter, the player file's PRACT, QUICK and GPRIX Allowed Vehicles (and CURNT, the
   mode in use's), apart from the career's SinglePlayerFilter (sub_4654D0, sub_4E17C0, sub_473FF0): the game writes the
   career's only when it creates it (every class, sub_474BE0) and copies it into those three at each loading of the mod;
   the OPPONENT INFORMATION ticks and Auto-change Opponent List change those keys, never the career's (g_sp_filter). */

/* The ticks from the opponents' filter. */
static void classes_ticks(void) {
    int i;
    for (i = 0; i < g_opp_count; i++) g_opp_on[i] = (unsigned char)class_listed(g_sp_filter, g_opp_name[i]);
}

static void ensure_classes(void) {
    if (g_classes_rfm == g_rfm) return;
    g_classes_rfm = g_rfm;
    classes_build();
    classes_ticks();
}

/* The player file mirrors the opponents' filter in its "Allowed Vehicles" keys (CURNT, PRACT, QUICK, GPRIX), and the
   multiplayer one in MULTI's: the game saves them with its player object (M: read from the files of the player, where
   they match the careers' filters). */
static void filter_to_plr(void) {
    static const char *const keys[] = {"CURNT Allowed Vehicles", "PRACT Allowed Vehicles", "QUICK Allowed Vehicles", "GPRIX Allowed Vehicles"};
    size_t i;
    if (!g_player[0] || !g_career.path[0]) return;
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (profile_has_key(keys[i])) profile_set_text(0, keys[i], g_sp_filter);
    }
    profile_save();
}

/* The ticks became the opponents' filter (CURNT, then PRACT, QUICK and GPRIX when the page is left, sub_4E17C0): the
   player file's keys, not the career's filter. */
static void classes_to_filter(void) {
    size_t n = 0;
    int i;
    g_sp_filter[0] = 0;
    for (i = 0; i < g_opp_count && n + strlen(g_opp_name[i]) + 2 < sizeof(g_sp_filter); i++) {
        if (g_opp_on[i]) n += (size_t)snprintf(g_sp_filter + n, sizeof(g_sp_filter) - n, "|%s", g_opp_name[i]);
    }
    g_pool_valid = 0;
    filter_to_plr();
}

/* The vehicles of the rFm a filter takes (sub_47C580, mode 4: no unlock test, AI_ONLY and NO_AI cars kept). */
static int filter_count(const char *filter) {
    int i, n = 0;
    for (i = 0; g_cat && i < g_cat->vehicle_count; i++) {
        if (rfm_admits(&g_cat->vehicles[i]) && rfm_filter_match(filter, g_cat->vehicles[i].classes)) n++;
    }
    return n;
}

/* Auto-change Opponent List (player file, 1 by default; sub_473FF0), when the player picks a vehicle in the vehicle tree
   or the vehicle file list, and with a new career's first starting vehicle: the opponents' filter of the single-player
   modes becomes the class the vehicle's installed upgrades score (upgrades_score_class; every type at level 0 for a car
   not owned) when that class takes a vehicle of the rFm; else the class among the VEH's Classes (split at spaces, commas,
   tabs) that takes a number of the rFm's vehicles nearest to 4 (the first on ties; none taking a vehicle: no change).
   The game writes it into PRACT, QUICK and GPRIX Allowed Vehicles; the port's working filter is the career's
   SinglePlayerFilter, which the player file mirrors (filter_to_plr). */
static void auto_opponents(void) {
    const CatalogItem *car = g_cat ? content_selected_vehicle(g_cat) : 0;
    char pick[256] = "", classes[256], *tok, line[400];
    int best = 0x7FFFFFFF;
    if (!car || !g_player[0] || !g_career.path[0] || settings_value("Auto-change Opponent List", 1.0f) == 0.0f) return;
    refresh_upgrades();
    str_copy(pick, sizeof(pick), upgrades_score_class(&g_upgrades, career_owned(&g_career, car->path)));
    if (!pick[0] || filter_count(pick) <= 0) {
        pick[0] = 0;
        str_copy(classes, sizeof(classes), car->classes);
        for (tok = strtok(classes, " ,\t\n"); tok; tok = strtok(0, " ,\t\n")) {
            int i, n = 0;
            for (i = 0; g_cat && i < g_cat->vehicle_count; i++) {
                if (rfm_admits(&g_cat->vehicles[i]) && rfm_filter_match(tok, g_cat->vehicles[i].classes)) n++;
            }
            if (n > 0 && abs(n - 4) < abs(best - 4)) {
                best = n;
                str_copy(pick, sizeof(pick), tok);
            }
        }
        if (!pick[0] || filter_count(pick) <= 0) return;
    }
    snprintf(line, sizeof(line), "career: Auto-change Opponent List: %s -> \"%s\"", car->stem, pick);
    apps_log(line);
    if (strcmp(g_sp_filter, pick) == 0) return;
    str_copy(g_sp_filter, sizeof(g_sp_filter), pick);
    g_pool_valid = 0;
    if (g_classes_rfm == g_rfm) classes_ticks();
    filter_to_plr();
}

/* The rFm season of the championship being raced: the career's current season (by name), else the season picked. */
static int champ_rfm_season(void) {
    const Rfm *rfm = current_rfm();
    const CareerSeason *cs = career_current_season(&g_career);
    int i;
    for (i = 0; cs && rfm && i < rfm->season_count; i++) {
        if (strcasecmp(rfm->seasons[i].name, cs->name) == 0) return i;
    }
    return rfm && g_season >= 0 && g_season < rfm->season_count ? g_season : -1;
}

/* The possible opponents (sub_47C580, mode 1): the vehicles of the rFm whose Classes pass SinglePlayerFilter with
   "!NO_AI", without the unlock test. A championship draws from its season's Vehicle Filter. */
static int car_in_pool(const CatalogItem *car, const char *filter) {
    return rfm_admits(car) && rfm_filter_match(filter, car->classes);
}

/* The opponents' pool, in catalogue order. Made again only when the filter, the career or the mode changes (a series
   can hold thousands of cars). */
static int *g_pool;
static int g_pool_count, g_pool_cap;
/* Test word (main.c "seq=", item "filter=CLASSES"): the opponents' filter for the run, in place of the career's, which
   is neither changed nor saved. */
static char g_test_filter[128];

/* The monitor's DRIVE (APP_BUTTON_TOREALTIME), also the test word "redrive=T"'s press: leaving to drive, the car is
   prepared from the garage's setup through tempGarage.svm (spec_garage_moniteur 7.1), then the main loop puts the
   player in it (race_start_drive). */
void apps_test_drive(void) {
    if (race_active() && !race_driving()) garage_prepare_car();
    g_request = APPS_REQ_DRIVE;
}

void apps_test_filter(const char *classes) {
    str_copy(g_test_filter, sizeof(g_test_filter), classes ? classes : "");
    g_pool_valid = 0;
}

/* The Vehicle Filter of a championship's season (sub_4727F0, spec_championnat 1.3, 13 No. 10): its block's, else the
   rFm's root's, else CHAMP Allowed Vehicles, a space and the root's (empty then). */
static void season_vehicle_filter(const RfmSeason *rs, char *out, size_t cap) {
    const Rfm *rfm = current_rfm();
    if (rs && rs->vehicle_filter[0]) str_copy(out, cap, rs->vehicle_filter);
    else if (rfm && rfm->vehicle_filter[0]) str_copy(out, cap, rfm->vehicle_filter);
    else snprintf(out, cap, "%s ", settings_string("CHAMP Allowed Vehicles", ""));
}

static void pool_make(const char *classes, int champ) {
    char filter[700];
    int i;
    if (g_pool_valid && g_pool_gen == g_career_gen && g_pool_mode == champ && strcmp(g_pool_filter, classes) == 0) return;
    if (!g_cat) return;
    if (g_pool_cap < g_cat->vehicle_count + 1) {
        g_pool_cap = g_cat->vehicle_count + 1;
        g_pool = xrealloc(g_pool, (size_t)g_pool_cap * sizeof(int));
    }
    snprintf(filter, sizeof(filter), "%s !NO_AI", classes);
    g_pool_count = 0;
    for (i = 0; i < g_cat->vehicle_count; i++) {
        if (car_in_pool(&g_cat->vehicles[i], filter)) g_pool[g_pool_count++] = i;
    }
    str_copy(g_pool_filter, sizeof(g_pool_filter), classes);
    g_pool_valid = 1;
    g_pool_gen = g_career_gen;
    g_pool_mode = champ;
}

static int g_no_player; /* below: the kiosk's session, the dedicated server */

static void pool_fill(void) {
    char classes[600];
    int champ = g_game_mode == GAME_MODE_CHAMPIONSHIP;
    if (champ) {
        const Rfm *rfm = current_rfm();
        int s = champ_rfm_season();
        season_vehicle_filter(rfm && s >= 0 ? &rfm->seasons[s] : 0, classes, sizeof(classes));
    } else if (g_game_mode == GAME_MODE_MULTIPLAYER && g_no_player && !g_test_filter[0] &&
               (g_career.mp_filter[0] || profile_get("MULTI Allowed Vehicles", classes, sizeof(classes)))) {
        /* The dedicated server: its multiplayer filter (the career's MultiPlayerFilter, else the player file's MULTI
           Allowed Vehicles), the vehicles its window's "Available Opponents" lists (spec_multijoueur 7.2). */
        if (g_career.mp_filter[0]) str_copy(classes, sizeof(classes), g_career.mp_filter);
    } else {
        str_copy(classes, sizeof(classes), g_test_filter[0] ? g_test_filter : g_sp_filter);
    }
    pool_make(classes, champ);
}

/* The opponents' filter of the mode (the results' VehiclesAllowed): the championship season's Vehicle Filter, else the
   career's SinglePlayerFilter. */
const char *apps_opponent_filter(void) {
    const Rfm *rfm = current_rfm();
    if (g_game_mode == GAME_MODE_CHAMPIONSHIP) {
        int s = champ_rfm_season();
        if (s >= 0 && rfm->seasons[s].vehicle_filter[0]) return rfm->seasons[s].vehicle_filter;
        if (rfm && rfm->vehicle_filter[0]) return rfm->vehicle_filter;
    }
    return g_sp_filter;
}

/* Multi Filter add all / remove all / invert all (codes 29 to 31, sub_477AB0). */
void apps_ai_filter(int mode) {
    int i;
    ensure_classes();
    for (i = 0; i < g_opp_count; i++) {
        if (mode == 1) g_opp_on[i] = 1;
        else if (mode == 2) g_opp_on[i] = (unsigned char)!g_opp_on[i];
        else g_opp_on[i] = 0;
    }
    classes_to_filter();
}

/* ---- the field of the weekend (the game's slots 1..): the draw (sub_471B20, spec_carriere 4) at each weekend of
   Test Day, Quick Race and Grand Prix, one more at each Add AI; a championship's active entries 0..A-1 with their
   drivers (sub_46D930, spec_championnat 2.2). g_field[d]: the catalogue index of entry d, -1 for a season's VEH not
   found. ---- */
static int *g_field;
static int g_field_n, g_field_cap, g_field_on;
static char (*g_field_name)[128];
/* The multiplayer's field (net.c, apps_net_field): the session's other cars come from the server, none drawn; each entry's
   upgrade code as its machine sent it (spec_multijoueur 9.4). */
static int g_net_field;
static unsigned char (*g_field_code)[9];
static int g_field_champ;

static void field_room(int n) {
    int was = g_field_cap;
    if (n <= g_field_cap) return;
    g_field_cap = n + 8;
    g_field = xrealloc(g_field, (size_t)g_field_cap * sizeof(int));
    g_field_name = xrealloc(g_field_name, (size_t)g_field_cap * sizeof(*g_field_name));
    g_field_code = xrealloc(g_field_code, (size_t)g_field_cap * sizeof(*g_field_code));
    memset(g_field_code + was, 0, (size_t)(g_field_cap - was) * sizeof(*g_field_code));
}

/* The talents' QualifyingAbility (DriversDir's .rcd files, a block per driver name), read once per install, and the
   block's "Driver Info" keys APP_TEXTVALUE_DRIVERSTATS shows (sub_4E6E40): Nationality, DateofBirth, Starts, Poles,
   Wins, DriversChampionships (compared without case; "" a key the block lacks). */
#define TALENT_INFO 6
static const char *const k_talent_info[TALENT_INFO] = {"Nationality", "DateofBirth", "Starts", "Poles", "Wins", "DriversChampionships"};
typedef struct TalentQ {
    char name[64];
    float q;
    int has_q;
    char info[TALENT_INFO][32];
    unsigned char has_info; /* bit k: the block has key k */
} TalentQ;
static TalentQ *g_talent;
static int g_talent_n, g_talent_cap, g_talent_read;

static void talents_read(void) {
    char rel[128], dir[PATH_CAP], *names = 0, *p;
    int count, k;
    if (g_talent_read) return;
    g_talent_read = 1;
    rfm_config_value(g_root, "DriversDir", "GAMEDATA\\TALENT\\", rel, sizeof(rel));
    for (p = rel; *p; p++) {
        if (*p == '\\') *p = '/';
    }
    k = (int)strlen(rel);
    while (k > 0 && rel[k - 1] == '/') rel[--k] = 0;
    if (!resolve_from(g_root, rel, dir, sizeof(dir))) return;
    count = dir_list(dir, &names);
    for (k = 0, p = names; k < count && p; k++, p += strlen(p) + 1) {
        size_t n = strlen(p);
        char path[PATH_CAP], name[64] = "";
        uint8_t *data = 0;
        size_t size = 0;
        char *t, *line;
        int depth = 0;
        if (n < 5 || strcasecmp(p + n - 4, ".rcd") != 0) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, p);
        if (!read_file(path, &data, &size) || !data) continue;
        t = xmalloc(size + 1);
        memcpy(t, data, size);
        t[size] = 0;
        free(data);
        for (line = t; line && *line;) {
            char *nl = strchr(line, '\n'), *c, *tr;
            if (nl) *nl = 0;
            c = strstr(line, "//");
            if (c) *c = 0;
            tr = str_trim(line);
            if (tr[0] == '{') {
                depth++;
            } else if (tr[0] == '}') {
                if (depth > 0) depth--;
            } else if (tr[0] && depth == 0) {
                /* A driver's block: its entry. */
                str_copy(name, sizeof(name), tr);
                if (g_talent_n >= g_talent_cap) {
                    g_talent_cap = g_talent_cap ? g_talent_cap * 2 : 64;
                    g_talent = xrealloc(g_talent, (size_t)g_talent_cap * sizeof(TalentQ));
                }
                memset(&g_talent[g_talent_n], 0, sizeof(TalentQ));
                str_copy(g_talent[g_talent_n++].name, sizeof(g_talent[0].name), name);
            } else if (depth == 1 && g_talent_n > 0 && name[0] && (c = strchr(tr, '='))) {
                TalentQ *e = &g_talent[g_talent_n - 1];
                char key[48];
                size_t kn = (size_t)(c - tr), ki;
                if (kn >= sizeof(key)) kn = sizeof(key) - 1;
                memcpy(key, tr, kn);
                key[kn] = 0;
                str_trim(key);
                if (strcasecmp(key, "QualifyingAbility") == 0) {
                    e->q = (float)atof(c + 1);
                    e->has_q = 1;
                }
                for (ki = 0; ki < TALENT_INFO; ki++) {
                    if (strcasecmp(key, k_talent_info[ki]) == 0) {
                        char *v = str_trim(c + 1);
                        str_copy(e->info[ki], sizeof(e->info[ki]), v);
                        e->has_info |= (unsigned char)(1u << ki);
                    }
                }
            }
            line = nl ? nl + 1 : 0;
        }
        free(t);
    }
    free(names);
}

static int talent_q(const char *driver, float *q, void *ctx) {
    int i;
    (void)ctx;
    talents_read();
    for (i = 0; i < g_talent_n; i++) {
        if (g_talent[i].has_q && strcasecmp(g_talent[i].name, driver) == 0) {
            *q = g_talent[i].q;
            return 1;
        }
    }
    return 0;
}

/* The talent block of that driver (the first of that name), 0 without one. */
static const TalentQ *talent_block(const char *driver) {
    int i;
    if (!driver || !driver[0]) return 0;
    talents_read();
    for (i = 0; i < g_talent_n; i++) {
        if (strcasecmp(g_talent[i].name, driver) == 0) return &g_talent[i];
    }
    return 0;
}

int apps_driver_nationality(const char *driver, char *out, size_t cap) {
    const TalentQ *t = talent_block(driver);
    out[0] = 0;
    if (!t || !(t->has_info & 1)) return 0;
    str_copy(out, cap, t->info[0]);
    return 1;
}

/* The driver of a VEH: Driver1, else Driver. */
static const char *veh_driver(const CatalogItem *car) {
    const char *d = content_field(car, "Driver1");
    return d[0] ? d : content_field(car, "Driver");
}

/* Max Vehicles Per Class of the event's GDB (sub_471B20): each child "class = most". */
static int draw_caps(OppCap *caps, int cap) {
    int sec = season_gdb_section("Max Vehicles Per Class"), n = 0;
    const char *name;
    if (sec < 0) return 0;
    while (n < cap && (name = season_child_name(sec, n))[0]) {
        str_copy(caps[n].cls, sizeof(caps[n].cls), name);
        caps[n].most = atoi(season_child_value(sec, n));
        n++;
    }
    return n;
}

/* The lookups of the championship and the career (sub_5BE880): the rFm, the selected track's GDB, the season (the
   championship's in mode 4, else none: the root). */
static void lookups_set(void) {
    const Rfm *rfm = current_rfm();
    const CareerSeason *cs = g_game_mode == GAME_MODE_CHAMPIONSHIP ? career_current_season(&g_career) : 0;
    season_lookup_set(rfm ? rfm->path : "", apps_track_path(), cs ? cs->name : "");
}

/* The game's draw of n opponents among the pool of the filter (its candidates in the base's order), the vehicles
   taken given; out: catalogue indices in the final order. Returns the count (0 without a candidate: the game's log
   line). */
static int draw_from_pool(int n, const char *const *taken, int nt, int *out) {
    OppCandidate *c;
    char (*desc)[64];
    int *pick, i, got;
    OppCap caps[16];
    if (!g_cat || n <= 0) return 0;
    if (g_pool_count == 0) {
        apps_log("No vehicles exist that satisfy filter passed to GenerateOpponents");
        return 0;
    }
    c = xmalloc((size_t)g_pool_count * sizeof(*c));
    desc = xmalloc((size_t)g_pool_count * sizeof(*desc));
    pick = xmalloc((size_t)n * sizeof(int));
    for (i = 0; i < g_pool_count; i++) {
        const CatalogItem *car = &g_cat->vehicles[g_pool[i]];
        const char *d = content_field(car, "Description");
        if (!d[0]) {
            /* "#" Number (4 characters at most), a space, Team (50 at most). */
            snprintf(desc[i], sizeof(desc[i]), "#%.4s %.50s", content_field(car, "Number"), content_field(car, "Team"));
            d = desc[i];
        }
        c[i].item = g_pool[i];
        c[i].path = car->path;
        c[i].classes = car->classes;
        c[i].description = d;
        c[i].driver = veh_driver(car);
    }
    lookups_set();
    got = opponents_draw(c, g_pool_count, n, taken, nt, apps_vehicle_path(), caps, draw_caps(caps, 16), talent_q, 0, pick);
    for (i = 0; i < got; i++) out[i] = c[pick[i]].item;
    free(c);
    free(desc);
    free(pick);
    return got;
}

static int g_no_player;

/* The opponents of the mode's option (Opponents of the mode, at most the rFm's Max Opponents outside a championship).
   Outside a championship the field (the game's Value, sub_45C070) is that number plus the local player's car, held to
   1 and to the event's Max Vehicles (its block of the track's GDB, sub_476CD0; 104 without the key): the cars drawn are
   that field less the player's. */
static int mode_opponents(void) {
    const Rfm *rfm = current_rfm();
    const SettingDef *def = settings_find(g_game_mode == GAME_MODE_CHAMPIONSHIP ? "APP_SPINBOX_CH_NUMOPPONENTS" : "APP_SPINBOX_GAMEOPT_OPPONENTS");
    int n = def ? (int)settings_get(def) : 0;
    if (n < 0) n = 0;
    if (g_game_mode != GAME_MODE_CHAMPIONSHIP && rfm && rfm->max_opponents > 0 && n > rfm->max_opponents) n = rfm->max_opponents;
    if (g_game_mode != GAME_MODE_CHAMPIONSHIP) {
        const char *mv;
        int field = n + (g_no_player ? 0 : 1), most = GAME_FIELD_MAX;
        lookups_set();
        mv = season_gdb_key("Max Vehicles");
        if (mv) most = (int)atol(mv);
        /* The game's order: at least 1, else held to the key (a key of 0 or less leaves no car). */
        if (field >= 1) {
            if (field > most) field = most;
        } else {
            field = 1;
        }
        n = field - (g_no_player ? 0 : 1);
        if (n < 0) n = 0;
    }
    return n;
}

/* The catalogue index of a .cch vehicle path: the whole path, else the file's name, without case (sub_46D930). */
static int catalog_of_cch(const char *file) {
    char full[PATH_CAP];
    const char *base = file, *q;
    int i;
    if (!g_cat || !file || !file[0]) return -1;
    for (q = file; *q; q++) {
        if (*q == '\\' || *q == '/') base = q + 1;
    }
    career_full_path(&g_career, file, full, sizeof(full));
    for (i = 0; i < g_cat->vehicle_count; i++) {
        if (strcasecmp(g_cat->vehicles[i].path, full) == 0) return i;
    }
    for (i = 0; i < g_cat->vehicle_count; i++) {
        const char *b = g_cat->vehicles[i].path, *r;
        for (r = b; *r; r++) {
            if (*r == '/' || *r == '\\') b = r + 1;
        }
        if (strcasecmp(b, base) == 0) return i;
    }
    return -1;
}

/* The season's entries as the field (sub_46D930): entry d's VEH and its driver. */
static void field_from_season(const CareerSeason *cs) {
    int a = career_season_opponents(cs), d;
    field_room(a);
    g_field_n = 0;
    for (d = 0; d < a; d++) {
        g_field[g_field_n] = catalog_of_cch(cs->entry[d].veh_file);
        str_copy(g_field_name[g_field_n], sizeof(g_field_name[0]), cs->entry[d].name);
        g_field_n++;
    }
    g_field_on = 1;
    g_field_champ = 1;
}

/* A new weekend's field (DynMan::Init, sub_472580): a championship takes its season's entries; Test Day with Private
   Test Day has none; otherwise the draw of the mode's opponents with the player's vehicle taken. */
/* The kiosk's session without the local player's car (apps.h; g_no_player above). */
void apps_set_no_player(int on) {
    g_no_player = on != 0;
}

static int g_dedicated;

void apps_set_dedicated(int on) {
    g_dedicated = on != 0;
}

void apps_weekend_field(void) {
    const CareerSeason *cs = career_current_season(&g_career);
    const char *taken[1];
    int n;
    /* The menus left for a track: the profile's general save writes the career (sub_4ED5E0, spec_championnat 7). */
    if (g_career.path[0]) career_save(&g_career);
    g_field_on = 0;
    g_field_n = 0;
    g_field_champ = 0;
    if (g_field_code) memset(g_field_code, 0, (size_t)g_field_cap * sizeof(*g_field_code));
    if (replay_field_on()) return;
    /* A multiplayer client: the cars come from the server's vehicle records (apps_net_entry_add), none is drawn. */
    if (g_net_field) {
        g_field_on = 1;
        return;
    }
    if (g_game_mode == GAME_MODE_CHAMPIONSHIP && cs) {
        field_from_season(cs);
        return;
    }
    g_field_on = 1;
    /* A private test day (Private Test Day, 1 by default): the player alone (sub_472580, spec_seances 6.1). */
    if (g_game_mode == GAME_MODE_PRACTICE && settings_value("Private Test Day", 1) > 0.5f) return;
    pool_fill();
    /* A multiplayer weekend's server starts with Minimum AI cars (spec_multijoueur 8.6, 8.7: the AI are the server's,
       added by Add AI). */
    n = g_game_mode == GAME_MODE_MULTIPLAYER ? (int)net_option("Minimum AI", 0) : mode_opponents();
    field_room(n);
    taken[0] = apps_vehicle_path();
    /* Without the local player's car (the kiosk, sub_472580): the player's vehicle is not taken (its name empty). */
    g_field_n = draw_from_pool(n, taken, g_no_player ? 0 : 1, g_field);
    for (n = 0; n < g_field_n; n++) str_copy(g_field_name[n], sizeof(g_field_name[0]), veh_driver(&g_cat->vehicles[g_field[n]]));
}

/* A multiplayer entry's upgrade code as its machine sent it (apps_ai_upgrade_code); 0 none. */
static int net_entry_code(int nth, unsigned char *code) {
    if (!g_field_on || nth < 0 || nth >= g_field_n || !g_field_code || !g_field_code[nth][8]) return 0;
    memcpy(code, g_field_code[nth], 8);
    return 1;
}

/* The multiplayer (net.c): a client's field is the server's cars (on), none drawn. */
void apps_net_field(int on) {
    g_net_field = on != 0;
}

/* A car of the multiplayer's session joins the weekend's field as the next entry (net.c: a client's car on the server,
   every other car on a client): its VEH by file name among the installed vehicles, its driver's name, its upgrade code
   (0: the VEH's own); the entry's index, -1 when the vehicle is not installed ("Vehicle File Missing",
   spec_multijoueur 13.5). The next ai_add takes it. */
int apps_net_entry_add(const char *veh_file, const char *driver, const unsigned char *code) {
    const CatalogItem *car = vehicle_named(veh_file ? veh_file : "");
    int n;
    if (!car || !g_cat) return -1;
    g_field_on = 1;
    n = g_field_n;
    field_room(n + 1);
    g_field[n] = (int)(car - g_cat->vehicles);
    str_copy(g_field_name[n], sizeof(g_field_name[0]), driver && driver[0] ? driver : veh_driver(car));
    memset(g_field_code[n], 0, sizeof(g_field_code[0]));
    if (code) {
        memcpy(g_field_code[n], code, 8);
        g_field_code[n][8] = 1;
    }
    g_field_n = n + 1;
    return n;
}

/* A VEH of the installed vehicles by its file name (a passenger's car must be there: "Vehicle File Missing"). */
int apps_net_vehicle_known(const char *veh_file) {
    return vehicle_named(veh_file ? veh_file : "") != 0;
}

int apps_net_track_known(const char *gdb_file) {
    int i;
    for (i = 0; g_cat && gdb_file && gdb_file[0] && i < g_cat->track_count; i++) {
        const char *p = g_cat->tracks[i].path, *b = p, *c;
        for (c = p; *c; c++) {
            if (*c == '/' || *c == '\\') b = c + 1;
        }
        if (strcasecmp(b, gdb_file) == 0) return 1;
    }
    return 0;
}

/* The archives of Mods mounted again (remount 0: as they are, their reading changed: the multiplayer session's
   archives) and the lists read again (a download added an archive; the folders of Mods left out or brought back,
   apps_mods_online); the series in use opened again when it is still there (else none). */
static void lists_reload_ex(const char *why, int remount) {
    const Rfm *rfm = apps_rfm();
    char file[64] = "";
    uint64_t t0 = thread_now_us();
    char line[240];
    if (rfm) str_copy(file, sizeof(file), rfm->file);
    if (remount) modfs_remount(g_root, plat_mods_disabled(), rfm ? rfm->path : "", apps_log);
    /* The career of the series is saved before its deals go with the catalogue (as series_files does). */
    if (g_career.path[0]) career_save(&g_career);
    career_close(&g_career);
    memset(&g_career, 0, sizeof(g_career));
    content_scan(g_root);
    rfm_scan(g_root, &g_rfms);
    g_rfm = file[0] ? rfm_find(&g_rfms, file) : -1;
    deals_build();
    g_upgrades_for[0] = 0;
    sound_files_changed();
    /* The series in use opened again over the new catalogue (its filter of the vehicles and the tracks, its career):
       apps_test_series opens only another series, so that a join whose series was already the current one found its
       new car and its track out of the old filter ("not found in the series", seen on 2 December 2026 when the series'
       rFm had come by a download that stopped before). */
    if (g_rfm >= 0) open_mod(g_rfm);
    snprintf(line, sizeof(line), "%s: %d series, %d vehicles, %d tracks (%.0f ms)", why, g_rfms.count, g_cat ? g_cat->vehicle_count : 0,
             g_cat ? g_cat->track_count : 0, (double)(thread_now_us() - t0) / 1000.0);
    apps_log(line);
}

static void lists_reload(const char *why) {
    lists_reload_ex(why, 1);
}

void apps_net_lists_reload(void) {
    lists_reload("netdl: the lists read again after the download");
}

/* ---- the multiplayer session's archives (modfs.h modfs_session; docs/MULTIPLAYER.md, "Same name, other content") ---- */

static int g_net_sess;

void apps_net_session(const char *paths, size_t each, int n, const struct ModfsView *views, int nviews, int remount) {
    const char *p[MODFS_SESSION_MAX] = {0};
    ModfsChange c;
    int k, r;
    if (n < 0) n = 0;
    if (n > MODFS_SESSION_MAX) n = MODFS_SESSION_MAX;
    for (k = 0; k < n; k++) p[k] = paths + (size_t)k * each;
    r = modfs_session(p, n, views, nviews, apps_log, &c);
    g_net_sess = n > 0;
    /* the servers' copies this session reads: their last read now, in use until it ends (srvcopy.h) */
    srvcopy_session(g_root, p, n, net_server() ? net_server()->name : "", apps_log);
    if (r < 0 || remount)
        lists_reload_ex(n ? "netdl: the session's archives mounted, the lists read again" : "netdl: the session over, the archives mounted again, the lists read again", 1);
    else if (r > 0)
        lists_reload_ex(n ? "netdl: the session's archives read first, the lists read again" : "netdl: the session over, the lists read again", 0);
}

int apps_net_session_on(void) {
    return g_net_sess;
}

int apps_net_pick_track(const char *gdb_stem) {
    size_t len = gdb_stem ? strlen(gdb_stem) : 0;
    int i, best = -1;
    if (!g_cat || !len) return 0;
    for (i = 0; i < g_cat->visible_track_count; i++) {
        const CatalogItem *t = &g_cat->tracks[g_cat->visible_tracks[i]];
        const char *b = t->path, *c, *dot;
        for (c = t->path; *c; c++)
            if (*c == '/' || *c == '\\') b = c + 1;
        dot = strrchr(b, '.');
        if ((dot ? (size_t)(dot - b) : strlen(b)) != len || strncasecmp(b, gdb_stem, len) != 0) continue;
        if (best < 0) best = i;
        if (modfs_session_has(t->path)) {
            best = i;
            break;
        }
    }
    if (best < 0) return 0;
    g_cat->track_pick = best;
    return 1;
}

/* ---- the folders of Mods, offline only (modfs.h modfs_set_folders; docs/MODS.md, "A mod as a folder (for modders)") ---- */

/* The user's decision of 4 December 2026: the multiplayer (its pages, a server, a client, the dedicated server) reads
   the archives of Mods only, a folder of Mods (a mod being edited) offline only. g_offline_rfm: the series in use
   offline when the multiplayer took the folders away, opened again when they come back; g_folder_rfm: that series (or
   the profile's at the start of a dedicated server) was only in a folder: no server can run it (the message, and the
   creation page's LOAD CIRCUIT refused until the player chooses another series). (g_offline_rfm, g_folder_rfm: above
   save_choice) */
static const char *folder_message(void) {
    return port_tr("This mod is a folder: Repack it on the Mods page to play online.");
}

/* The series file was not found (the folders left out): 1 when a folder of Mods has it (the log says which). */
static int series_in_folder(const char *file) {
    char folder[256], line[400];
    if (!file || !file[0] || modfs_folders() || !modfs_folder_has(g_root, file, folder, sizeof(folder))) return 0;
    snprintf(line, sizeof(line),
             "mods: the series %s is only in the folder Mods/%s/ (a mod being edited, offline): no server can run it; repack it "
             "(Open-rFactor.exe's Mods page) to play it online",
             file, folder);
    apps_log(line);
    str_copy(g_folder_rfm, sizeof(g_folder_rfm), file);
    return 1;
}

const char *apps_mp_folder_series(void) {
    return g_folder_rfm;
}

int apps_mods_online(int online) {
    char file[64] = "";
    int index;
    if (!port_on(PORT_MOD_FOLDERS) || modfs_folders() == !online) return 0;
    modfs_set_folders(online ? 0 : 1);
    /* no folder in Mods at the last mount: the archives are the same, nothing to read again */
    if (!modfs_folder_count()) return 0;
    if (apps_rfm()) str_copy(file, sizeof(file), apps_rfm()->file);
    if (online) {
        str_copy(g_offline_rfm, sizeof(g_offline_rfm), file);
        g_folder_rfm[0] = 0;
        lists_reload("mods: online: the lists read again without the folders of Mods (the multiplayer reads the archives only)");
        if (g_rfm < 0 && series_in_folder(file)) {
            /* the series of the profile stays its choice (Game Description, not written): another one meanwhile */
            index = rfm_find(&g_rfms, "SRGrandPrix05.rfm");
            if (index < 0 && g_rfms.count > 0) index = 0;
            if (index >= 0) open_mod(index);
            apps_set_message(folder_message());
        }
    } else {
        lists_reload("mods: offline: the lists read again with the folders of Mods");
        if (g_offline_rfm[0] && g_folder_rfm[0]) {
            /* the player's series offline back, unless he chose another one meanwhile (g_folder_rfm cleared) */
            index = rfm_find(&g_rfms, g_offline_rfm);
            if (index >= 0 && index != g_rfm) open_mod(index);
        }
        g_offline_rfm[0] = 0;
        g_folder_rfm[0] = 0;
    }
    return 1;
}

int apps_net_vehicle_path(const char *veh_file, char *out, size_t cap) {
    const CatalogItem *car = vehicle_named(veh_file ? veh_file : "");
    if (!car || !out || !cap) return 0;
    str_copy(out, cap, car->path);
    return 1;
}

/* The player's car's VEH file name and the upgrade code of its installed levels (the ready message). */
const char *apps_net_vehicle_file(void) {
    const char *p = apps_vehicle_path(), *b = p, *c;
    for (c = p; c && *c; c++) {
        if (*c == '/' || *c == '\\') b = c + 1;
    }
    return b ? b : "";
}

/* The current series' rFm file name, "" none. */
const char *apps_net_rfm_file(void) {
    const Rfm *r = apps_rfm();
    const char *p = r ? r->path : "", *b = p, *c;
    for (c = p; *c; c++) {
        if (*c == '/' || *c == '\\') b = c + 1;
    }
    return b;
}

int apps_ai_count(void) {
    if (replay_field_on()) return g_rf_count;
    if (g_field_on) return g_field_n;
    if (g_game_mode == GAME_MODE_PRACTICE && settings_value("Private Test Day", 1) > 0.5f) return 0;
    pool_fill();
    if (!g_cat || g_pool_count == 0) return 0;
    return mode_opponents();
}

/* Add AI (sub_4D8E70): one more drawn, every car of the session taken (the player's and the weekend's entries). */
static void field_add_one(void) {
    const char **taken;
    int nt = 0, d, got;
    if (!g_cat) return;
    pool_fill();
    taken = xmalloc((size_t)(g_field_n + 1) * sizeof(char *));
    taken[nt++] = apps_vehicle_path();
    for (d = 0; d < g_field_n; d++) {
        if (g_field[d] >= 0) taken[nt++] = g_cat->vehicles[g_field[d]].path;
    }
    field_room(g_field_n + 1);
    got = draw_from_pool(1, taken, nt, &g_field[g_field_n]);
    free(taken);
    if (got > 0) {
        str_copy(g_field_name[g_field_n], sizeof(g_field_name[0]), veh_driver(&g_cat->vehicles[g_field[g_field_n]]));
        g_field_n++;
    }
}

static const CatalogItem *ai_nth(int nth) {
    if (replay_field_on()) return nth >= 0 && nth < g_rf_count ? g_rf_item[nth] : 0;
    if (!g_cat || nth < 0) return 0;
    if (g_field_on) {
        if (nth == g_field_n && !g_field_champ) field_add_one();
        return nth < g_field_n && g_field[nth] >= 0 ? &g_cat->vehicles[g_field[nth]] : 0;
    }
    pool_fill();
    if (g_pool_count == 0) return 0;
    return &g_cat->vehicles[g_pool[nth % g_pool_count]];
}

/* The driver's name of entry nth: the season's, else the VEH's (Driver1, Driver), else its label. */
static const char *ai_driver_name(int nth, const CatalogItem *car) {
    if (replay_field_on()) return car ? (car->label[0] ? car->label : car->stem) : "";
    if (g_field_on && nth >= 0 && nth < g_field_n && g_field_name[nth][0]) return g_field_name[nth];
    if (car && veh_driver(car)[0]) return veh_driver(car);
    return car ? (car->label[0] ? car->label : car->stem) : "";
}

struct ClassPick {
    char *out;
    size_t cap;
    int found;
};

static void first_class_cb(const char *token, void *ctx) {
    struct ClassPick *pick = ctx;
    if (pick->found || opp_flag(token)) return;
    str_copy(pick->out, pick->cap, token);
    pick->found = 1;
}

static void first_class(const char *classes, char *out, size_t cap) {
    struct ClassPick pick;
    if (!out || cap < 1) return;
    out[0] = 0;
    pick.out = out;
    pick.cap = cap;
    pick.found = 0;
    opp_each_token(classes, first_class_cb, &pick);
}

int apps_ai_car(int nth, char *label, size_t cap) {
    const CatalogItem *car = ai_nth(nth);
    if (!car) return 0;
    if (label && cap) str_copy(label, cap, car->label[0] ? car->label : car->stem);
    return 1;
}

int apps_ai_paint(int nth, char *dir, size_t dcap, char *livery, size_t lcap) {
    const CatalogItem *car = ai_nth(nth);
    const char *paint;
    if (dir && dcap) dir[0] = 0;
    if (livery && lcap) livery[0] = 0;
    if (!car) return 0;
    paint = content_field(car, "DefaultLivery");
    if (!paint[0]) return 0;
    if (dir && dcap) parent_of(car->path, dir, dcap);
    if (livery && lcap) str_copy(livery, lcap, paint);
    return 1;
}

/* The safety car: the rFm's SafetyCar (.veh file name, matched without its folder among the known
   vehicles), else safetycar.veh, else the first vehicle; with its folder and DefaultLivery. */
int apps_safety_car(char *path, size_t cap, char *dir, size_t dcap, char *livery, size_t lcap) {
    const Rfm *rfm = apps_rfm();
    const char *want = rfm && rfm->safety_car[0] ? rfm->safety_car : "safetycar.veh";
    const CatalogItem *pick = 0;
    int i;
    if (path && cap) path[0] = 0;
    if (dir && dcap) dir[0] = 0;
    if (livery && lcap) livery[0] = 0;
    if (!g_cat || g_cat->vehicle_count <= 0) return 0;
    for (i = 0; i < g_cat->vehicle_count && !pick; i++) {
        const char *p = g_cat->vehicles[i].path, *base = p, *s;
        for (s = p; *s; s++) {
            if (*s == '/' || *s == '\\') base = s + 1;
        }
        if (strcasecmp(base, want) == 0) pick = &g_cat->vehicles[i];
    }
    if (!pick) pick = &g_cat->vehicles[0];
    if (path && cap) str_copy(path, cap, pick->path);
    if (dir && dcap) parent_of(pick->path, dir, dcap);
    if (livery && lcap) str_copy(livery, lcap, content_field(pick, "DefaultLivery"));
    return 1;
}

int apps_ai_file(int nth, char *path, size_t cap) {
    const CatalogItem *car = ai_nth(nth);
    if (!path || cap < 2) return 0;
    path[0] = 0;
    if (!car || !car->path[0]) return 0;
    str_copy(path, cap, car->path);
    return 1;
}

int apps_ai_info(int nth, char *name, size_t ncap, char *team, size_t tcap, char *cls, size_t ccap) {
    const CatalogItem *car = ai_nth(nth);
    if (!car) return 0;
    /* The slot's driver (sub_46D930, sub_472580): the season's name, else the VEH's Driver1 or Driver. */
    if (name && ncap) str_copy(name, ncap, ai_driver_name(nth, car));
    if (team && tcap) str_copy(team, tcap, car->team);
    if (cls && ccap) first_class(car->classes, cls, ccap);
    return 1;
}

void apps_driver(char *name, size_t ncap, char *team, size_t tcap, char *cls, size_t ccap) {
    const CatalogItem *car = g_cat ? content_selected_vehicle(g_cat) : 0;
    if (name && ncap) str_copy(name, ncap, g_player[0] ? g_player : "Player");
    if (team && tcap) str_copy(team, tcap, car ? car->team : "");
    if (cls && ccap) first_class(car ? car->classes : "", cls, ccap);
}

/* The career's credits (the steward's disqualifications and fines name 2 % of them, spec_penalites 2.4) and the
   game's way of writing an amount (thousands separated by commas). */
int apps_career_money(void) {
    return g_career.money;
}

/* The steward's debit of a fine or a disqualification (sub_46EE70, called at once by sub_467030 and sub_467D60):
   Money += round(-FineMoneyMult x X), saturated; the credits it took (before less after). */
int apps_career_debit(float x) {
    int before = g_career.money;
    career_add_money(&g_career, career_round(-g_career.mult[2 * CAREER_PAY_FINE + 1] * x));
    g_career_gen++;
    return before - g_career.money;
}

/* The season of the rules' lookups (the game's dword_75288C, read by sub_5BE730; spec_seances 2): the one the menus set
   for the lookups (lookups_set: the championship's current season, none outside it, as the game's menus set or clear it
   through sub_4654D0), "" without one. */
const char *apps_season_name(void) {
    const CareerSeason *cs = g_game_mode == GAME_MODE_CHAMPIONSHIP ? career_current_season(&g_career) : 0;
    return cs ? cs->name : "";
}

void apps_money_text(int value, char *out, size_t cap) {
    money_text(value, out, cap);
}

/* The monitor's row r, as rFactor writes it (spec_commissaire 2; sub_4E3400, sub_45F810, sub_4D7830 as landmarks):
   place, driver, team, place in the class, class, laps (race: done/total), TIME, GAP, tab separated. TIME is the race
   time at the flag in a race ("--:--.---" before), the best lap otherwise; a disqualified car shows "DQ" there, a
   retired one its retirement reason. GAP is to the leader: "+mm:ss.sss" or "+n Lap(s)", "--:--.---" for the leader
   on the road and for retired or disqualified cars. */
/* The monitor's grid: the row chosen (Boot reads it; -2 none, -1 the player's, else the AI car) and the car whose lap
   times the list shows (its vehicle slot, -1 none: the standings), the game's "right click" on a driver (sub_4CA710):
   on the Vita a second press on the row already chosen; a press in the lap list goes back to the standings. */
static int g_grid_pick = -2, g_lap_slot = -1;

static void lap_text(float t, char *out, size_t cap) {
    if (t > 0 && t < 36000.0f) {
        int m = (int)(t / 60.0f);
        snprintf(out, cap, "%d:%06.3f", m, t - (float)m * 60.0f);
    } else {
        str_copy(out, cap, "--:--.---");
    }
}

/* The pinned driver's lap table (sub_4D7C40), in the standings' columns: its place at that lap ("-" past 104), its
   name, the three sector times ("m:ss.sss" two spaces apart, " " without them), its place in the class at that lap (the
   cars of its class that ran the lap ahead of it), the class, the lap's number, the lap's time ("--:--.---" without one)
   and the gap to its best lap ("+m:ss.sss"; "--:--.---" without a time or a best). The game also works out the lap's
   average speed (OfficialMeters of the GDB, sub_4C0EE0, over the time) but leaves it out of the row. The rows: its laps
   recorded, at most its laps done; none: the standings again. Sets *best when this lap is its best (the list's
   chosen row). */
static int lap_row(const RaceStanding *stand, int n, int me, int k, char *line, size_t cap, int *best) {
    const RaceStanding *s = &stand[me];
    const ResultsLap *laps, *l;
    char t[24], gap[24], sec[80], place[8], cplace[8];
    int nl = results_laps(g_lap_slot, &laps), j, cp = 1;
    if (nl > s->laps) nl = s->laps;
    if (k < 0 || k >= nl) return 0;
    l = &laps[k];
    for (j = 0; j < n; j++) {
        const ResultsLap *o;
        if (strcasecmp(stand[j].cls, s->cls) != 0) continue;
        if (results_laps(stand[j].ai < 0 ? 0 : ai_slot(stand[j].ai), &o) > k && o[k].place < l->place) cp++;
    }
    snprintf(place, sizeof(place), "%d", l->place);
    snprintf(cplace, sizeof(cplace), "%d", cp);
    if (l->place > 104) {
        str_copy(place, sizeof(place), "-");
        str_copy(cplace, sizeof(cplace), "-");
    }
    if (l->s1 > 0 && l->s2 > 0 && l->time > 0) {
        char a[24], b[24], c[24];
        lap_text(l->s1, a, sizeof(a));
        lap_text(l->s2 - l->s1, b, sizeof(b));
        lap_text(l->time - l->s2, c, sizeof(c));
        snprintf(sec, sizeof(sec), "%s  %s  %s", a, b, c);
    } else {
        str_copy(sec, sizeof(sec), " ");
    }
    lap_text(l->time, t, sizeof(t));
    str_copy(gap, sizeof(gap), "--:--.---");
    *best = 0;
    if (l->time > 0 && s->best > 0) {
        float d = l->time - s->best;
        int m;
        if (d < 0) d = 0;
        m = (int)(d / 60.0f);
        snprintf(gap, sizeof(gap), "+%d:%06.3f", m, d - (float)m * 60.0f);
        *best = d == 0;
    }
    snprintf(line, cap, "%s\t%s\t%s\t%s\t%s\t%d\t%s\t%s", place, s->name, sec, cplace, s->cls, k + 1, t, gap);
    return 1;
}

/* The standings' entry of the pinned driver, -1 when its car is gone or has no lap done (the pin then drops). */
static int lap_driver(const RaceStanding *stand, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if ((stand[i].ai < 0 ? 0 : ai_slot(stand[i].ai)) == g_lap_slot) return stand[i].laps >= 1 ? i : -1;
    }
    return -1;
}

static void monitor_row(const RaceStanding *stand, int r, char *line, size_t cap) {
    static const char *const why[10] = {"DNF", "Engine", "Gearbox", "Clutch", "Suspension", "Brakes", "Accident", "Clutch",
                                        "Electronics", "Fuel"};
    const RaceStanding *s = &stand[r];
    int race = race_session_is_race(), total = race_laps_total(), green = race_green();
    char tim[24], gap[24], laps[24], name[40], team[24], cls[12];
    int k, cplace = 1, done = s->laps > 0 ? s->laps : 0, show = 0;
    str_copy(name, sizeof(name), s->name);
    str_copy(team, sizeof(team), s->team);
    str_copy(cls, sizeof(cls), s->cls);
    for (k = 0; k < r; k++) {
        if (strcasecmp(stand[k].cls, s->cls) == 0) cplace++;
    }
    /* The laps column (sub_4E3400): in a qualifying and a race "laps/limit" ("--" without one), the laps held to the
       limit only without No AI Control (spec_controle_ia 2.6); elsewhere the laps. */
    {
        int kind = race_session_kind(), limit = race_lap_limit();
        if (kind == 5 || kind == 7) {
            if (limit > 0 && done > limit && settings_value("No AI Control", 1.0f) < 0.5f) done = limit;
            if (limit > 0) snprintf(laps, sizeof(laps), "%d/%d", done, limit);
            else snprintf(laps, sizeof(laps), "%d/--", done);
        } else {
            snprintf(laps, sizeof(laps), "%d", done);
        }
    }
    (void)total;
    str_copy(tim, sizeof(tim), "--:--.---");
    if (race) {
        if (s->status == 1 && s->laps > 0 && s->finish_t > 0) {
            int h = (int)(s->finish_t / 3600.0f), m = (int)((s->finish_t - (float)h * 3600.0f) / 60.0f);
            float sec = s->finish_t - (float)h * 3600.0f - (float)m * 60.0f;
            snprintf(tim, sizeof(tim), "%d:%02d:%06.3f", h, m, sec < 0 ? 0 : sec);
        }
    } else if (s->best > 0 && s->best < 36000.0f) {
        int m = (int)(s->best / 60.0f);
        snprintf(tim, sizeof(tim), "%d:%06.3f", m, s->best - (float)m * 60.0f);
    }
    /* "DQ" and the reasons through the dictionary (sub_45F810). */
    if (s->status == 3) str_copy(tim, sizeof(tim), lang_tr("DQ"));
    else if (race && s->status == 2) str_copy(tim, sizeof(tim), lang_tr(why[s->dnf_why > 0 && s->dnf_why < 10 ? s->dnf_why : 0]));
    str_copy(gap, sizeof(gap), "--:--.---");
    if (!race) {
        /* Best laps against the leader's. */
        if (s->status != 3 && s->best > 0 && stand[0].best > 0) {
            float d = s->best - stand[0].best;
            if (d < 0) d = -d;
            if (d == 0) {
                str_copy(gap, sizeof(gap), " 00:00.000");
            } else {
                int m = (int)(d / 60.0f);
                snprintf(gap, sizeof(gap), "+%02d:%06.3f", m, d - (float)m * 60.0f);
            }
        }
    } else if (s->status == 1) {
        show = 2;
    } else if (s->status == 0 && green && (s->laps_down > 0 || s->gap > 0)) {
        show = 1;
    }
    if (show && s->laps_down > 0) {
        snprintf(gap, sizeof(gap), "+%d %s", s->laps_down, s->laps_down == 1 ? "Lap" : "Laps");
    } else if (show && s->gap == 0) {
        str_copy(gap, sizeof(gap), " 00:00.000");
    } else if (show) {
        int m = (int)(s->gap / 60.0f);
        snprintf(gap, sizeof(gap), "+%02d:%06.3f", m, s->gap - (float)m * 60.0f);
    }
    snprintf(line, cap, "%d\t%s\t%s\t%d\t%s\t%s\t%s\t%s", r + 1, name, team, cplace, cls, laps, tim, gap);
}

int apps_monitor_line(int r, char *line, size_t cap) {
    RaceStanding stand[race_field_n()];
    int n = race_standings(stand, race_field_n());
    if (!line || cap < 1 || r < 0 || r >= n) return 0;
    monitor_row(stand, r, line, cap);
    return 1;
}

static void activate_row(ListKind kind, const Row *row);

/* Emulator test only ("sessiontest"): a press on row r of the monitor's grid, and its row r as the list shows it (the
   standings, or the lap list of a driver). */
void apps_grid_press(int r) {
    Row row;
    memset(&row, 0, sizeof(row));
    row.id = g_lap_slot >= 0 ? 1000 + r : r;
    activate_row(LIST_RACEGRID, &row);
}

int apps_grid_line(int r, char *line, size_t cap) {
    if (g_lap_slot >= 0) {
        RaceStanding stand[race_field_n()];
        int n = race_standings(stand, race_field_n()), me = lap_driver(stand, n), best;
        if (me >= 0) return lap_row(stand, n, me, r, line, cap, &best);
        g_lap_slot = -1;
    }
    return apps_monitor_line(r, line, cap);
}

static void build_rows(ListKind kind, int all, const char *font, int width) {
    char text[1536];
    const CatalogItem *car = content_selected_vehicle(g_cat);
    int i;
    rows_reset();
    switch (kind) {
    case LIST_SERIES:
        for (i = 0; i < g_rfms.count; i++) {
            Row *row = push_row(g_rfms.items[i].name, ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == g_rfm);
        }
        break;
    case LIST_VEHICLE_TREE:
        build_vehicle_tree(all);
        break;
    case LIST_VEHICLE_FILES:
        for (i = 0; i < content_row_car_count(g_cat); i++) {
            const CatalogItem *c = content_row_car(g_cat, i);
            char price[24];
            Row *row;
            /* The game's line (sub_4D2270, class 55): the VEH's Description, a tab, the vehicle's price with a comma
               every three digits (sub_5BD6C0); the columns are Caption2's ("1 170"). */
            char desc[200], who[NET_NAME_MAX + 1];
            int used = mp_used(c, who, sizeof(who));
            money_text(c->base_price, price, sizeof(price));
            veh_description(c, desc, sizeof(desc));
            /* ~MP Used Cars: a car another driver has on the server, its driver's name in the price's place */
            snprintf(text, sizeof(text), "%s\t%s", desc, used ? who : price);
            row = push_row(text, ROW_LEAF, 0, i);
            if (row) {
                row->selected = (char)(i == g_cat->vehicle_pick);
                if (used) row->color = MP_USED_COLOR;
            }
        }
        break;
    case LIST_VEHICLES:
        for (i = 0; i < g_cat->visible_count; i++) {
            const CatalogItem *c = &g_cat->vehicles[g_cat->visible[i]];
            Row *row = push_row(c->label, ROW_LEAF, 0, i);
            if (row) {
                row->selected = (char)(c == car);
                row->owned = (char)(career_owned(&g_career, c->path) != 0);
            }
        }
        break;
    case LIST_TEAMS:
        for (i = 0; i < g_cat->row_count; i++) {
            if (g_cat->rows[i].team_first >= 0) {
                Row *row = push_row(g_cat->rows[i].text, ROW_LEAF, 0, i);
                if (row) row->selected = (char)(i == g_cat->row_pick);
            }
        }
        break;
    case LIST_UPGRADES:
        build_upgrades(all);
        break;
    case LIST_TRACKS:
        for (i = 0; i < g_cat->visible_track_count; i++) {
            Row *row = push_row(g_cat->tracks[g_cat->visible_tracks[i]].label, ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == g_cat->track_pick);
        }
        break;
    case LIST_TRACK_TREE:
        build_track_tree(all);
        break;
    case LIST_SKINS:
        /* One row per skin entry, its label; the current skin's row marked; no row without entries (sub_4D5710). */
        if (car) {
            const SkinEntry *e;
            int n, k;
            skin_follow(car);
            n = content_skins(car, &e);
            for (k = 0; k < n; k++) {
                Row *row = push_row(e[k].label, ROW_LEAF, 0, k);
                if (row) row->selected = (char)(strcasecmp(e[k].path, g_skin) == 0);
            }
        }
        break;
    case LIST_OPP_FILTER: {
        int i;
        ensure_classes();
        for (i = 0; i < g_opp_count; i++) {
            Row *row = push_row(g_opp_name[i], ROW_LEAF, 0, i);
            if (row) {
                row->owned = (char)g_opp_on[i];
                row->selected = (char)(i == g_opp_filter_pick);
            }
        }
        break;
    }
    case LIST_RACEGRID: {
        RaceStanding stand[race_field_n()];
        int n = race_standings(stand, race_field_n()), r, race = race_session_is_race();
        if (g_lap_slot >= 0) {
            int me = lap_driver(stand, n), k, best;
            char line[192];
            for (k = 0; me >= 0 && lap_row(stand, n, me, k, line, sizeof(line), &best); k++) {
                Row *row = push_row(line, ROW_LEAF, 0, 1000 + k);
                if (row) row->selected = (char)best;
            }
            if (me >= 0) break;
            /* The car gone or without a lap done: the standings again (sub_4D7C40). */
            g_lap_slot = -1;
        }
        for (r = 0; r < n; r++) {
            char line[192];
            Row *row;
            monitor_row(stand, r, line, sizeof(line));
            row = push_row(line, ROW_LEAF, 0, r);
            if (row) {
                row->selected = (char)(stand[r].ai == race_watched_ai());
                /* The grey icon (sub_4E3400): disqualified, or retired in a race. */
                row->icon = (char)(stand[r].status == 3 || (race && stand[r].status == 2));
            }
        }
        break;
    }
    case LIST_STANDINGS: {
        /* "Name\tTeam\tPoints", not a list to pick from (row id -3); the row icons' fonts are not installed. */
        int n;
        for (n = 0; n < g_stand_n; n++) push_row(g_stand_rows[n], ROW_PLAIN, 0, -3);
        break;
    }
    case LIST_OPP_CARS: {
        int n;
        pool_fill();
        for (n = 0; g_cat && n < g_pool_count; n++) {
            const CatalogItem *c = &g_cat->vehicles[g_pool[n]];
            Row *row = push_row(c->label[0] ? c->label : c->stem, ROW_LEAF, 0, n);
            if (row) row->selected = (char)(n == g_opp_list_pick);
        }
        break;
    }
    case LIST_SEASONS: {
        /* Three columns (Caption2 "0 200 350"): FullSeasonName (else the name), the state, the entry fee. */
        static const char *const state[] = {"In Progress", "Available", "Locked", "Insufficient Funds", "Need A Vehicle: "};
        const Rfm *rfm = current_rfm();
        season_states_update();
        for (i = 0; rfm && i < rfm->season_count; i++) {
            const RfmSeason *s = &rfm->seasons[i];
            int st = g_season_state[i];
            char fee[48] = "";
            Row *row;
            if (s->entry_fee > 0 && (st == SEASON_FUNDS || st == SEASON_AVAILABLE)) {
                char money[24];
                money_text(s->entry_fee, money, sizeof(money));
                snprintf(fee, sizeof(fee), "%s %s", lang_tr("Entry Fee:"), money);
            }
            /* The state and "Entry Fee:" through the dictionary (sub_4EC820). */
            snprintf(text, sizeof(text), "%s\t%s%s\t%s", s->full_name[0] ? s->full_name : s->name, lang_tr(state[st]), st == SEASON_NEED ? s->vehicle_filter : "",
                     fee);
            row = push_row(text, season_pickable(i) ? ROW_LEAF : ROW_PLAIN, 0, i);
            if (row) {
                row->selected = (char)(i == g_season);
            }
        }
        break;
    }
    case LIST_SEASON_VEHICLES: {
        int k, pick = season_vehicle_pick();
        for (k = 0; k < g_sv_count; k++) {
            const CatalogItem *c = g_owned_item[g_sv_index[k]];
            Row *row = push_row(c->label, ROW_LEAF, 0, k);
            if (row) {
                row->selected = (char)(k == pick);
                row->owned = 1;
            }
        }
        break;
    }
    case LIST_HELMETS:
    case LIST_NATIONS: {
        /* The helmets of HelmetsDir and the nationalities (the flags of OptionsFlags): the profile's is marked. */
        int which = kind == LIST_NATIONS, k, n = names_count(which);
        const char *now = settings_string(names_key(which), "");
        for (k = 0; k < n; k++) {
            Row *row = push_row(names_at(which, k), ROW_LEAF, 0, k);
            if (row) row->selected = (char)(strcasecmp(names_at(which, k), now) == 0);
        }
        break;
    }
    case LIST_TRACKSTATS: {
        const char *p = stats_text();
        while (p && *p) {
            const char *nl = strchr(p, '\n');
            size_t n = nl ? (size_t)(nl - p) : strlen(p);
            if (n >= sizeof(text)) n = sizeof(text) - 1;
            memcpy(text, p, n);
            text[n] = 0;
            push_row(text, ROW_PLAIN, 0, -1);
            p = nl ? nl + 1 : 0;
        }
        break;
    }
    case LIST_DRIVER_STATS: {
        /* APP_TEXTVALUE_DRIVERSTATS (sub_4E6E40, no gizmo of the installed UI.OSC: for a mod's): a first row of a tab
           alone, then, when the talent block of the selected vehicle's Driver is found, "Driver:" and its name, then each
           key the block has, its label, a tab and its value as written. */
        static const char *const labels[TALENT_INFO] = {"Nationality:", "Date Of Birth:", "Starts:", "Pole Positions:", "Wins:",
                                                        "Drivers Championships:"};
        const CatalogItem *car = content_selected_vehicle(g_cat);
        const char *driver = car ? content_field(car, "Driver") : "";
        const TalentQ *tb = talent_block(driver);
        int k;
        push_row("\t", ROW_PLAIN, 0, -1);
        if (tb) {
            snprintf(text, sizeof(text), "%s\t%s", lang_tr("Driver:"), driver);
            push_row(text, ROW_PLAIN, 0, -1);
            for (k = 0; k < TALENT_INFO; k++) {
                if (!(tb->has_info & (1u << k))) continue;
                snprintf(text, sizeof(text), "%s\t%s", lang_tr(labels[k]), tb->info[k]);
                push_row(text, ROW_PLAIN, 0, -1);
            }
        }
        break;
    }
    case LIST_DESC_RFM:
        expand_template("rfm.uit", 0, 0, text, sizeof(text));
        push_wrapped(font, text, width);
        break;
    case LIST_DESC_VEHICLE:
        break;
    case LIST_DESC_TRACK:
        expand_template("track.uit", content_selected_track(g_cat), 1, text, sizeof(text));
        push_wrapped(font, text, width);
        break;
    case LIST_DESC_UPGRADE:
        refresh_upgrades();
        if (g_up_type == UP_PKG && g_up_level >= 0 && g_up_level < g_upgrades.class_count) {
            /* A class package (sub_4E1420, then sub_4CC710): its price, the levels the car does not own yet
               (career_package_price), and the game's own description. */
            char price[24];
            size_t n = 0;
            int p = career_package_price(&g_career, deal_for(car), &g_upgrades, g_up_level);
            text[0] = 0;
            money_text(p, price, sizeof(price));
            if (p != 0) n += (size_t)snprintf(text + n, sizeof(text) - n, "Price: %s\n\n", price);
            if (n < sizeof(text))
                snprintf(text + n, sizeof(text) - n, "Description: %s\n\n",
                         lang_tr("This is a standard class package which is used by AIs.  It is also used in multiplayer if the server has set fixed upgrades."));
            push_wrapped(font, text, width);
        } else if (g_up_type >= 0 && g_up_type < g_upgrades.type_count && g_up_level >= 0 && g_up_level < g_upgrades.types[g_up_type].level_count) {
            /* sub_4CC710: "Price: <price>", an empty line, "Description: <text>", an empty line, "Prerequisite: ...",
               "Minimum Class: ...", each part only when the level has it; the prerequisite of an Incremental type's level
               above 1 is the level below it (sub_4E1420). */
            const UpgradeType *ty = &g_upgrades.types[g_up_type];
            const UpgradeLevel *lv = &ty->levels[g_up_level];
            const char *pre = ty->incremental && g_up_level > 1 ? ty->levels[g_up_level - 1].name : "";
            char price[24];
            size_t n = 0;
            text[0] = 0;
            money_text(lv->price, price, sizeof(price));
            /* "Price:" whenever the level has one (dword_AB9188 not 0: Shift Street's -1 too). */
            if (lv->price != 0) n += (size_t)snprintf(text + n, sizeof(text) - n, "Price: %s\n\n", price);
            if (lv->description[0]) n += (size_t)snprintf(text + n, sizeof(text) - n, "Description: %s\n\n", lv->description);
            if (pre[0] && n < sizeof(text)) n += (size_t)snprintf(text + n, sizeof(text) - n, "Prerequisite: %s\n\n", pre);
            if (lv->min_class[0] && n < sizeof(text)) snprintf(text + n, sizeof(text) - n, "Minimum Class: %s\n\n", lv->min_class);
            push_wrapped(font, text, width);
        }
        break;
    case LIST_DESC_SKIN:
        /* The current entry (sub_4D5A60): "Painted by: " and its painter, then each free line of its .txt; the
           description is not repeated. */
        if (car) {
            const SkinEntry *e;
            int n, k;
            skin_follow(car);
            n = content_skins(car, &e);
            for (k = 0; k < n; k++) {
                if (strcasecmp(e[k].path, g_skin) != 0) continue;
                snprintf(text, sizeof(text), "%s%s\n%s", lang_tr("Painted by: "), e[k].painter, e[k].lines);
                push_wrapped(font, text, width);
                break;
            }
        }
        break;
    case LIST_CONTROLS:
        /* The game's 133 commands under the names its page shows (spec_menus_seance_options 6.3, spec_commandes 1.1):
           name, tab, binding. */
        for (i = 0; i < controls_rows(); i++) {
            Row *row;
            controls_row_text(i, text, sizeof(text));
            row = push_row(text, ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == g_control_pick);
        }
        break;
    case LIST_REPLAY_FILES:
        if (!g_rp_listed) replay_files_refresh();
        for (i = 0; i < g_rp_count; i++) {
            char name[192], *dot;
            Row *row;
            str_copy(name, sizeof(name), replay_file_name(i));
            dot = strrchr(name, '.');
            if (dot) *dot = 0;
            row = push_row(name, ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == g_rp_pick);
        }
        break;
    case LIST_DESC_REPLAY:
        if (replay_describe(text, sizeof(text))) push_wrapped(font, text, width);
        break;
    case LIST_MP_GAMES: {
        /* The server list (spec_multijoueur 3.2): the LAN search's answers, the Internet list's and the servers added by
           address, as they come, sorted again when the update is over: game name, circuit, players, ping. A row picked
           before a new sort is let go (its place is another server's). */
        static int gen;
        if (gen != net_list_generation()) gen = net_list_generation(), g_mp_pick = -1;
        for (i = 0; i < net_list_count(); i++) {
            NetServerInfo si;
            char addr[64];
            int ping = 0;
            Row *row;
            if (!net_list_entry(i, &si, addr, sizeof(addr), &ping)) continue;
            /* The list's columns: the name, then (from the second stop) the series, the circuit, the players, the ping.
               The name alone, as the game's (docs/MULTIPLAYER.md, "The server list: the name alone"): how a row is
               reached and a server of another version (its join refused, "Incompatible game versions.") go to the log
               only; this machine's own server is not listed. */
            snprintf(text, sizeof(text), "%s\t\t%s\t%s\t%d/%d\t%d", si.name, si.rfm, si.track, si.players, si.max_players, ping);
            row = push_row(text, ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == g_mp_pick);
        }
        break;
    }
    case LIST_QUAL_LEFT:
    case LIST_QUAL_RIGHT: {
        /* Edit Grid's panes (sub_4C1430): each car's current driver's name; a car gone from the field leaves its pane. */
        int pane = kind == LIST_QUAL_RIGHT, k;
        for (i = 0, k = 0; i < QUAL_N && g_qual[pane][i] != -2; i++) {
            int c = g_qual[pane][i];
            char team[8], cls[8];
            if (c >= 0 && !ai_present(c)) continue;
            g_qual[pane][k++] = c;
            if (c < 0) apps_driver(text, sizeof(text), team, sizeof(team), cls, sizeof(cls));
            else ai_driver(c, text, sizeof(text), team, sizeof(team), cls, sizeof(cls));
            push_row(text, ROW_LEAF, 0, k - 1);
        }
        if (k < QUAL_N) g_qual[pane][k] = -2;
        break;
    }
    case LIST_MP_BOOKMARKS:
        /* The favourites: their names; one picked is asked for its information and comes into the server list. */
        for (i = 0; i < net_bookmark_count(); i++) {
            Row *row = push_row(net_bookmark_name(i), ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == g_mp_book);
        }
        break;
    case LIST_CHAT:
        for (i = 0; i < g_chat_n; i++) chat_wrap(font, width, g_chat[i].text, g_chat[i].color);
        for (i = 0; i < g_row_count; i++) g_rows[i].selected = (char)(g_chat_pick < 0 ? i == g_row_count - 1 : i == g_chat_pick);
        break;
    case LIST_SETUP_FOLDERS:
        /* UserData/<player>/Settings/<folder> (spec_garage_moniteur 5.2, 6.1). */
        for (i = 0; i < garage_folder_count(); i++) {
            Row *row = push_row(garage_folder_text(i), ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == garage_folder_picked());
        }
        break;
    case LIST_SETUP_FILES:
        for (i = 0; i < garage_file_count(); i++) {
            Row *row = push_row(garage_file_row(i), ROW_LEAF, 0, i);
            if (row) row->selected = (char)(i == garage_file_picked());
        }
        break;
    default:
        break;
    }
}

static void build_vehicle_desc(const char *tpl, const char *font, int width) {
    char text[1536];
    const CatalogItem *car = content_selected_vehicle(g_cat);
    rows_reset();
    expand_template(tpl, car, 0, text, sizeof(text));
    if (car && g_career.experience < car->unlock_experience && !career_owned(&g_career, car->path)) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof(text) - n, "\nAdditional experience points needed: %d", car->unlock_experience - g_career.experience);
    }
    push_wrapped(font, text, width);
}

/* ---- list geometry ---- */

static void corner_rect(const Attribute *a, int i, int gx, int gy, int gh, int *x, int *y, int *w, int *h) {
    *x = gx + a->offsets[i][0];
    *y = gy + a->offsets[i][1];
    *w = a->offsets[i + 1][0] - a->offsets[i][0];
    *h = a->offsets[i + 1][1] - a->offsets[i][1];
    if (*y + *h > gy + gh) {
        *h = gy + gh - *y;
    }
}

/* The class draws as a scroll box (Generic_ScrollBox and its classes, drawn by sub_5096D0: the thumb is frame 5 between
   Offset_Pair 6 and 7, the items' frames 6 and up) rather than as a select box (Generic_SelectBox and its classes,
   sub_4FE940 / sub_5027F0: the thumb is frame 3 under Offset_Pair 0, frame 4 under the chosen and hovered lines). Read
   from the factories' tables (spec_interface_restante 6, which counted the track tree among the select boxes: its table
   draws with sub_5096D0, as the vehicle and upgrade trees and the opponents' filter). */
static int scroll_family(const char *kind) {
    static const char *const names[] = {"APP_SELBOX_VEHICLETREELIST", "APP_SELBOX_VEHICLETREELIST_MP", "APP_SELBOX_UPGRADETREELIST",
                                        "APP_SELBOX_UPGRADETREELIST_MP", "APP_SELBOX_TRACKTREELIST", "APP_SELBOX_OPPONENTFILTER",
                                        "AGN_UNIQUE_SELBOX_FILTER_SCROLL_BOX"};
    size_t i;
    if (strncasecmp(kind, "APP_UNIQUE_SCROLLBOX_", 21) == 0) return 1;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcasecmp(kind, names[i]) == 0) return 1;
    }
    return 0;
}

static void list_geom(const Gizmo *g, const Attribute *a, int w, int h, ListGeom *o) {
    int scroll = scroll_family(g->kind);
    memset(o, 0, sizeof(*o));
    o->tx = g->x + 4;
    o->ty = g->y + 4;
    o->tw = w - 8;
    o->th = h - 8;
    o->row_h = 16;
    if (a && scroll && a->offset_count >= 8) {
        corner_rect(a, 0, g->x, g->y, h, &o->ux, &o->uy, &o->uw, &o->uh);
        corner_rect(a, 2, g->x, g->y, h, &o->dx, &o->dy, &o->dw, &o->dh);
        corner_rect(a, 4, g->x, g->y, h, &o->tx, &o->ty, &o->tw, &o->th);
        corner_rect(a, 6, g->x, g->y, h, &o->bx, &o->by, &o->bw, &o->bh);
        o->tree = a->frame_count >= 14;
        o->thumb = 5;
        o->has_bar = 1;
        o->row_h = o->tree ? 19 : 16;
    } else if (a && !scroll && a->offset_count >= 4) {
        corner_rect(a, 0, g->x, g->y, h, &o->bx, &o->by, &o->bw, &o->bh);
        corner_rect(a, 2, g->x, g->y, h, &o->tx, &o->ty, &o->tw, &o->th);
        o->ux = o->bx;
        o->uy = g->y + 3;
        o->uw = o->bw;
        o->uh = o->by - o->uy;
        o->dx = o->bx;
        o->dy = o->by + o->bh;
        o->dw = o->bw;
        o->dh = g->y + h - 3 - o->dy;
        o->thumb = 3;
        o->has_bar = 1;
        o->g_y = g->y;
        o->g_h = h;
    }
    /* APP_Unique_Display_TrackStats is a select box too: its lines are added by the select box's sub_508C20
       (sub_4CDBF0); the real game's statistics show lines 14 units apart (21 November 2026 capture). */
    if (!scroll && (strncasecmp(g->kind, "APP_SELBOX_", 11) == 0 || strncasecmp(g->kind, "APP_UNIQUE_SELBOX_", 18) == 0 ||
                    strcasecmp(g->kind, "APP_UNIQUE_DISPLAY_TRACKSTATS") == 0)) {
        /* A select box's line (sub_5021C0): the height of "Ttgjz" measured in its first font at the font's Scale (the
           cell less 2, truncated: sub_511EC0, sub_5E2E70) plus the line spacing, the first number of Caption3 (read
           when a line is added, sub_508C20; 0 by the constructor, sub_508B80). 14 for 12fonttest: the real game's
           vehicle list shows 9 lines where 16 gave 8 (21 November 2026 capture). */
        int lh = (int)ui_text_height(ui_attr_font(a, 0)) + atoi(g->caption3);
        o->row_h = lh > 0 ? lh : 1;
    }
}

static const Attribute *attr_of(const Gizmo *g) {
    return g_menu ? menu_gizmo_attribute(g_menu, g) : 0;
}

static int visible_rows(const ListGeom *geom) {
    int n = geom->th / geom->row_h;
    return n < 1 ? 1 : n;
}

static void prepare_rows(ListKind kind, const Gizmo *g, const ListGeom *geom, int all) {
    const char *font = ui_attr_font(attr_of(g), 0);
    int width = geom->tw - 4;
    if (kind == LIST_DESC_VEHICLE) {
        build_vehicle_desc(g->caption[0] ? g->caption : "vehicle.uit", font, width);
    } else {
        build_rows(kind, all, font, width);
    }
}

/* The vehicle and upgrade trees are no select boxes in the game but scroll boxes (their own classes on a scroll box,
   spec_pc_video 9.8.11): their place is in units of the menus' space, from 0 to the rows' height less the box's. The
   game's mouse moves them so (box_pointer); the finger (port choice ~Touch Gestures, the Vita) keeps whole lines. */
static int scroll_box(ListKind kind) {
    return (kind == LIST_VEHICLE_TREE || kind == LIST_UPGRADES) && !port_on(PORT_TOUCH_GESTURES);
}

static int box_most(const ListGeom *geom) {
    int most = g_row_count * geom->row_h - geom->th;
    return most > 0 ? most : 0;
}

static int box_pos(ListKind kind, const ListGeom *geom) {
    return g_scroll[kind] * geom->row_h + g_scroll_u[kind];
}

static void box_set(ListKind kind, const ListGeom *geom, int pos) {
    int most = box_most(geom);
    if (pos > most) pos = most;
    if (pos < 0) pos = 0;
    g_scroll[kind] = pos / geom->row_h;
    g_scroll_u[kind] = pos % geom->row_h;
}

static void clamp_scroll(ListKind kind, const ListGeom *geom) {
    int max = g_row_count - visible_rows(geom);
    if (scroll_box(kind)) {
        box_set(kind, geom, box_pos(kind, geom));
        return;
    }
    g_scroll_u[kind] = 0;
    if (g_scroll[kind] > max) g_scroll[kind] = max;
    if (g_scroll[kind] < 0) g_scroll[kind] = 0;
}

static void ensure_selected_visible(ListKind kind, const ListGeom *geom) {
    int i;
    int visible = visible_rows(geom);
    for (i = 0; i < g_row_count; i++) {
        if (g_rows[i].selected) {
            if (i < g_scroll[kind]) g_scroll[kind] = i;
            if (i >= g_scroll[kind] + visible) g_scroll[kind] = i - visible + 1;
            break;
        }
    }
    clamp_scroll(kind, geom);
}

/* The thumb of a list's bar as drawn: its top (ty) and height (th), and its travel (returned): the bar's height less the
   thumb's, the thumb at travel x first line shown / most lines scrolled. */
static int list_thumb(ListKind kind, const ListGeom *geom, const Attribute *a, int visible, int *ty, int *th) {
    const FrameInfo *thumb = a && geom->thumb < a->frame_count ? &a->frames[geom->thumb] : 0;
    int range;
    *th = thumb ? thumb->h : 20;
    range = geom->bh - *th;
    if (scroll_box(kind)) {
        /* A scroll box: its place over its most, times the travel (drawn at the nearest unit). */
        int most = box_most(geom);
        *ty = geom->by + (range > 0 && most > 0 ? (int)((float)box_pos(kind, geom) / (float)most * (float)range + 0.5f) : 0);
        return range;
    }
    /* A select box (spec_pc_video 9.8.3, spec_interface_restante 6): first line / most x travel, + 0.5 truncated, the
       thumb kept within the widget's rectangle [top; bottom - its height]. */
    *ty = geom->by + (range > 0 && g_row_count > visible ? (int)((float)g_scroll[kind] / (float)(g_row_count - visible) * (float)range + 0.5f) : 0);
    if (geom->g_h > 0) {
        if (*ty > geom->g_y + geom->g_h - *th) *ty = geom->g_y + geom->g_h - *th;
        if (*ty < geom->g_y) *ty = geom->g_y;
    }
    return range;
}

static void draw_list(ListKind kind, const Gizmo *g, int w, int h, int hover_y) {
    const Attribute *a = attr_of(g);
    ListGeom geom;
    int visible, i;
    const char *f_normal = ui_attr_font(a, 0);
    const char *f_hover;
    const char *f_selected;
    int columns;
    list_geom(g, a, w, h, &geom);
    /* A select box's line (sub_502340): the chosen one in Font2, the one under the pointer in Font3, the others in their
       own font when their filler gave one, else Font1, in their own colour when it gave one (none of the single-player
       lists does: every line their fillers add, sub_508C20, has no colour). The trees keep the port's fonts. */
    f_selected = ui_attr_font(a, geom.tree ? 0 : 1);
    f_hover = ui_attr_font(a, geom.tree ? 1 : 2);
    if (a && a->frame_count) {
        ui_attr_frame(a, 0, g->x, g->y);
    }
    prepare_rows(kind, g, &geom, 0);
    if (g_refill[kind]) {
        g_refill[kind] = 0;
        ensure_selected_visible(kind, &geom);
    }
    clamp_scroll(kind, &geom);
    visible = visible_rows(&geom);
    {
        int first;
        columns = !geom.tree && sscanf(g->caption2, "%d", &first) == 1;
    }
    ui_clip(geom.tx, geom.ty, geom.tw, geom.th);
    for (i = 0; i < visible + (g_scroll_u[kind] ? 1 : 0) && g_scroll[kind] + i < g_row_count; i++) {
        const Row *row = &g_rows[g_scroll[kind] + i];
        int y = geom.ty + i * geom.row_h - g_scroll_u[kind];
        int indent = row->depth * TREE_INDENT;
        int text_x = geom.tx + 2 + indent;
        int hover = hover_y >= y && hover_y < y + geom.row_h && row->type != ROW_PLAIN;
        const char *font = row->type == ROW_PLAIN ? f_normal : row->selected ? f_selected : hover ? f_hover : f_normal;
        unsigned color = 0;
        if (geom.tree && a) {
            int frame;
            if (row->type == ROW_FOLDER) {
                frame = row->open ? (hover ? 13 : 12) : (hover ? 11 : 10);
            } else if (kind == LIST_OPP_FILTER) {
                /* scroll_small_filters: 6 / 7 a green tick (class ticked), 12 / 13 a cross (not ticked), the second of
                   each for the row picked (read from the images, M). */
                frame = row->owned ? (row->selected ? 7 : 6) : (row->selected ? 13 : 12);
            } else {
                frame = row->owned ? (row->selected ? 9 : 8) : (row->selected ? 7 : 6);
            }
            ui_attr_frame(a, frame, geom.tx - 2 + indent, y);
            text_x = geom.tx + 22 + indent;
        } else {
            /* A select box's frame 4, when its set has one, under the chosen line and under the line under the pointer,
               at the text's left (Offset_Pair 2.x), centred on the line (sub_5027F0); without it only the fonts tell
               them apart (Font3 chosen, Font2 under the pointer). */
            if ((row->selected || hover) && row->type != ROW_PLAIN && a && a->frame_count > 4 && !scroll_family(g->kind)) {
                ui_attr_frame(a, 4, geom.tx, y + (geom.row_h - a->frames[4].h) / 2);
            }
        }
        if (row->color && !row->selected && !hover) color = row->color;
        if (row->icon) {
            /* Drawn when the image is installed (it is not in the player's copy of the game). */
            ui_surface("FTIM14GreyOutlined.bmp", geom.tx, y, geom.row_h, geom.row_h);
        }
        /* A line of a select box whose Caption2 gives columns goes to them even without a tab: its text is the first
           column's ("Circuit: Brianza_JR" at the first offset, 10, in the real game's statistics, 21 November 2026). */
        if (strchr(ROW_TEXT(row), '\t') || columns) {
            /* Caption2 is the column offsets from the list's left edge. Two offsets or eight, same path. */
            char col[8][48];
            int offs[8] = {4, 80, 0, 0, 0, 0, 0, 0};
            int nc, k, ntxt = 0;
            const char *p = ROW_TEXT(row);
            while (ntxt < 8) {
                const char *tab = strchr(p, '\t');
                size_t len = tab ? (size_t)(tab - p) : strlen(p);
                if (len > 47) len = 47;
                memcpy(col[ntxt], p, len);
                col[ntxt][len] = 0;
                ntxt++;
                if (!tab) break;
                p = tab + 1;
            }
            nc = sscanf(g->caption2, "%d %d %d %d %d %d %d %d", &offs[0], &offs[1], &offs[2], &offs[3], &offs[4], &offs[5],
                        &offs[6], &offs[7]);
            if (nc < 1) {
                offs[0] = 4;
                nc = 1;
            }
            /* Each column from the lines' left edge (Offset_Pair 2.x) plus its offset plus one unit: where the real game
               puts "Academy Racer #04" and "18,500" of the vehicle list ("1 170"; 21 November 2026 capture, M on the
               unit). */
            for (k = 0; k < ntxt; k++) {
                float x = (float)(geom.tx + (k < nc ? offs[k] : offs[nc - 1]) + 1);
                ui_text(font, x, (float)y + ((float)geom.row_h - ui_font_height(font)) * 0.5f, color, col[k]);
            }
            continue;
        }
        ui_text_box(font, text_x, y, geom.tx + geom.tw - text_x, geom.row_h, 'l', color, ROW_TEXT(row));
    }
    ui_unclip();
    if (geom.has_bar && a && (scroll_box(kind) ? box_most(&geom) > 0 : g_row_count > visible)) {
        const FrameInfo *thumb = geom.thumb < a->frame_count ? &a->frames[geom.thumb] : 0;
        int th, ty;
        list_thumb(kind, &geom, a, visible, &ty, &th);
        if (thumb) {
            ui_surface(thumb->surface, geom.bx, ty, thumb->w, thumb->h);
        }
    }
}

static int point_in(int x, int y, int rx, int ry, int rw, int rh) {
    return rw > 0 && rh > 0 && x >= rx && y >= ry && x < rx + rw && y < ry + rh;
}

static void activate_row(ListKind kind, const Row *row) {
    /* The message line is cleared before the row's action, which may write its own. */
    g_msg[0] = 0;
    switch (kind) {
    case LIST_SERIES:
        if (row->id != g_rfm) {
            open_mod(row->id);
            save_choice();
        }
        break;
    case LIST_VEHICLE_TREE:
        if (row->type == ROW_FOLDER) {
            tree_open()[row->id] = (unsigned char)!tree_open()[row->id];
        } else {
            /* ~MP Used Cars: a team's first car another driver's, its first free one; all of them, refused */
            int pick = mp_used_free(row->id);
            if (pick < 0) {
                char who[NET_NAME_MAX + 1] = "";
                int first, end;
                if (content_team_range(g_cat, row->id, &first, &end) && first < end) mp_used(&g_cat->vehicles[g_cat->visible[first]], who, sizeof(who));
                mp_used_message(who);
                apps_log("mpused: a team whose every car is in use: refused");
                break;
            }
            g_cat->row_pick = row->id;
            g_cat->vehicle_pick = pick;
            g_scroll[LIST_VEHICLE_FILES] = 0;
            open_ancestors(row->id);
            remember_vehicle();
            auto_opponents();
        }
        break;
    case LIST_VEHICLE_FILES: {
        char who[NET_NAME_MAX + 1];
        if (mp_used(content_row_car(g_cat, row->id), who, sizeof(who))) {
            /* ~MP Used Cars: another driver's on the server, refused before the track loads */
            char line[160];
            mp_used_message(who);
            snprintf(line, sizeof(line), "mpused: the car of row %d refused (in use by %s)", row->id, who);
            apps_log(line);
            break;
        }
        g_cat->vehicle_pick = row->id;
        remember_vehicle();
        auto_opponents();
        break;
    }
    case LIST_VEHICLES:
        content_select_vehicle(g_cat, g_cat->vehicles[g_cat->visible[row->id]].path);
        open_ancestors(g_cat->row_pick);
        remember_vehicle();
        break;
    case LIST_TEAMS:
        g_cat->row_pick = row->id;
        g_cat->vehicle_pick = 0;
        remember_vehicle();
        break;
    case LIST_UPGRADES:
        if (row->id == UP_ROW_PKG) {
            g_up_pkg_open = (unsigned char)!g_up_pkg_open;
        } else if (row->id > UP_ROW_PKG) {
            /* A class package (sub_4E1420): the showroom shows each type at the class's level. */
            int t;
            g_up_type = UP_PKG;
            g_up_level = row->id - UP_ROW_PKG - 1;
            for (t = 0; t < g_upgrades.type_count && t < UPG_TYPES; t++) g_up_prev[t] = upgrades_class_level(&g_upgrades, g_up_level, g_upgrades.types[t].name);
            g_scroll[LIST_DESC_UPGRADE] = 0;
        } else if (row->type == ROW_FOLDER) {
            int t = row->id / UPG_LEVELS;
            g_up_open[t] = (unsigned char)!g_up_open[t];
        } else {
            g_up_type = row->id / UPG_LEVELS;
            g_up_level = row->id % UPG_LEVELS;
            g_up_open[g_up_type] = 1;
            /* The showroom shows the type at the level picked, the other types as they were (sub_4E1420). */
            g_up_prev[g_up_type] = g_up_level;
            g_scroll[LIST_DESC_UPGRADE] = 0;
        }
        break;
    case LIST_TRACKS:
        g_cat->track_pick = row->id;
        g_scroll[LIST_DESC_TRACK] = 0;
        open_track_ancestors();
        break;
    case LIST_TRACK_TREE:
        if (row->type == ROW_FOLDER) {
            track_open()[row->id] = (unsigned char)!track_open()[row->id];
        } else {
            g_cat->track_pick = g_cat->track_rows[row->id].team_first;
            g_scroll[LIST_DESC_TRACK] = 0;
            open_track_ancestors();
        }
        break;
    case LIST_SEASONS:
        if (season_pickable(row->id)) {
            g_season = row->id;
            champ_opponents_bounds();
        }
        break;
    case LIST_SEASON_VEHICLES:
        season_vehicles_update();
        if (row->id >= 0 && row->id < g_sv_count) {
            const CatalogItem *c = g_owned_item[g_sv_index[row->id]];
            if (content_select_vehicle(g_cat, c->path)) {
                open_ancestors(g_cat->row_pick);
                remember_vehicle();
            }
        }
        break;
    case LIST_HELMETS:
    case LIST_NATIONS: {
        int which = kind == LIST_NATIONS;
        if (row->id >= 0 && row->id < names_count(which)) settings_set_string(names_key(which), names_at(which, row->id));
        break;
    }
    case LIST_SKINS:
        skin_pick(row->id);
        break;
    case LIST_OPP_FILTER:
        /* A click ticks or unticks the class; the filter is written with the career (sub_4E1780 to sub_4E19F0). */
        ensure_classes();
        if (row->id >= 0 && row->id < g_opp_count) {
            g_opp_on[row->id] = (unsigned char)!g_opp_on[row->id];
            g_opp_filter_pick = row->id;
            classes_to_filter();
        }
        break;
    case LIST_OPP_CARS:
        g_opp_list_pick = row->id;
        break;
    case LIST_RACEGRID:
        if (g_lap_slot >= 0 || row->id >= 1000) {
            g_lap_slot = -1;
        } else {
            RaceStanding stand[race_field_n()];
            int n = race_standings(stand, race_field_n()), who = row->id < n ? stand[row->id].ai : -2;
            if (who == g_grid_pick && who != -2) {
                g_lap_slot = who < 0 ? 0 : ai_slot(who);
            } else {
                g_grid_pick = who;
                race_watch_row(row->id);
            }
        }
        break;
    case LIST_CONTROLS:
        /* A press on a row waits for the input in POPUP_CONTROL_SET (sub_4D7150); the d-pad only selects. */
        g_control_pick = row->id;
        if (!g_list_moving) {
            controls_capture_row(row->id);
            g_control_popup = nav_open("POPUP_CONTROL_SET");
        }
        break;
    case LIST_REPLAY_FILES:
        g_rp_pick = row->id;
        g_rp_info_ok = -1;
        g_scroll[LIST_DESC_REPLAY] = 0;
        break;
    case LIST_SETUP_FOLDERS:
        garage_pick_folder(row->id);
        g_scroll[LIST_SETUP_FILES] = 0;
        break;
    case LIST_SETUP_FILES:
        garage_pick_file(row->id);
        break;
    case LIST_CHAT:
        g_chat_pick = row->id;
        break;
    case LIST_MP_GAMES:
        g_mp_pick = row->id;
        /* protocol 19: its cars in use asked (a server with Unique Vehicle Check) */
        net_used_ask(row->id);
        break;
    case LIST_MP_BOOKMARKS:
        g_mp_book = row->id;
        net_bookmark_query(row->id);
        break;
    case LIST_QUAL_LEFT:
    case LIST_QUAL_RIGHT: {
        /* A double click (sub_4CEAD0, the system's 500 ms) moves the driver to the end of the other pane. */
        int pane = kind == LIST_QUAL_RIGHT;
        long long now = (long long)thread_now_us();
        if (g_qual_click_pane == pane && g_qual_click_row == row->id && now - g_qual_click_t <= 500000) {
            qual_move(pane, row->id);
            g_qual_click_row = -1;
        } else {
            g_qual_click_pane = pane;
            g_qual_click_row = row->id;
            g_qual_click_t = now;
        }
        break;
    }
    default:
        return;
    }
}

static int list_click(ListKind kind, const Gizmo *g, int w, int h, int x, int y) {
    ListGeom geom;
    int visible;
    list_geom(g, attr_of(g), w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    visible = visible_rows(&geom);
    if (geom.has_bar && point_in(x, y, geom.ux, geom.uy, geom.uw, geom.uh)) {
        g_scroll[kind]--;
    } else if (geom.has_bar && point_in(x, y, geom.dx, geom.dy, geom.dw, geom.dh)) {
        g_scroll[kind]++;
    } else if (geom.has_bar && point_in(x, y, geom.bx - 2, geom.by, geom.bw + 4, geom.bh)) {
        g_scroll[kind] = (g_row_count - visible) * (y - geom.by) / (geom.bh > 1 ? geom.bh : 1);
    } else if (point_in(x, y, geom.tx, geom.ty, geom.tw, geom.th)) {
        int index = (g_scroll[kind] * geom.row_h + g_scroll_u[kind] + y - geom.ty) / geom.row_h;
        if (index >= 0 && index < g_row_count && g_rows[index].type != ROW_PLAIN) {
            activate_row(kind, &g_rows[index]);
        }
    }
    clamp_scroll(kind, &geom);
    return 1;
}

/* ---- the Replay Studio's pages (spec_replay 9) ---- */

/* The time of a point of the timeline (sub_50B2D0) or of its pointer (sub_50B5A0): D x (x - left) / width, and
   D x (x - left - 5) / (width - 11), D the timeline's length; the time is not raised by the timeline's start (literal). */
static void studio_place(const Gizmo *g, int w, int x) {
    double a, b, t;
    studio_range(&a, &b);
    if (str_eq(g->kind, "APP_BUTTON_RF_TIMELINE_POINTER")) t = (b - a) * ((double)(x - g->x - 5) / (double)(unsigned)(w - 11));
    else t = (b - a) * ((double)(x - g->x) / (double)(unsigned)w);
    replay_studio_seek(t);
}

/* The timeline (sub_50B0B0): each clip a box from its start to its end over the widget's width (rounded), a unit apart
   from its neighbours; the current clip the whole height, the others 4 units in at the top and the bottom. Each box
   shows the clip's picture (a target the size of the box where the scene is drawn with the clip's camera, sub_541B30,
   race_studio_thumb): a white quad, its texture's coordinates 0 to 1 (spec_replay 9.9); nothing until it is made. */
static void studio_draw_timeline(const Gizmo *g, int w, int h) {
    int n = studio_clip_count(), cur = studio_current_clip(), i, full = h > 0 ? h + 1 : 0;
    double a, b, scale;
    studio_range(&a, &b);
    if (!replay_file_active() || n <= 0 || !(b - a > 0)) return;
    scale = 1.0 / (b - a) * (double)w;
    for (i = 0; i < n; i++) {
        float in, out;
        int x, cw, y, ch;
        studio_clip(i, &in, &out);
        x = g->x + (int)floor((double)in * scale + 0.5) + (i != 0);
        cw = (int)floor((double)(out - in) * scale + 0.5) - (i != 0) - (i < n - 1);
        y = g->y + (i == cur ? 0 : 4);
        ch = i == cur ? full : full - 8;
        if (cw > 0 && ch > 0) {
            float sx, sy, sw, sh;
            unsigned tex;
            ui_rect_to_screen(x, y, cw, ch, &sx, &sy, &sw, &sh);
            tex = race_studio_thumb(i, (int)(sw + 0.5f), (int)(sh + 0.5f));
            if (tex) glview_draw_sub(tex, sx, sy, sw, sh, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
        }
    }
}

/* The pointer (sub_50B470): TIMELINE_SLIDER_KNOB.bmp 11 x 18 at the time's place over the width less 11, and
   TIMELINE_SLIDER_LINE.bmp 1 wide under it down to the widget's bottom. */
static void studio_draw_pointer(const Gizmo *g, int w, int h) {
    double a, b;
    int x, full = h > 0 ? h + 1 : 0;
    if (!replay_file_active()) return;
    studio_range(&a, &b);
    if (!(b - a > 0)) return;
    x = (int)floor(studio_time() / (b - a) * (double)(unsigned)(w - 11) + 0.5) + g->x;
    ui_surface("TIMELINE_SLIDER_KNOB.bmp", x, g->y, 11, 18);
    if (full > 18) ui_surface("TIMELINE_SLIDER_LINE.bmp", x + 5, g->y + 18, 1, full - 18);
}

/* The studio's buttons on a file played (sub_50A990, sub_50C850, sub_50CBD0, sub_50C950): the speeds, the ends, the
   clips, the edits, the bookmarks, Save and Save As. 1 done, -1 done without the OSC's actions, 0 not one of them. */
static int studio_button(const char *kind) {
    static const struct { const char *kind; int speed; } sp[] = {
        {"APP_BUTTON_RF_PLAY", STUDIO_PLAY},         {"APP_BUTTON_RF_PLAYBACKWARD", STUDIO_BACK}, {"APP_BUTTON_RF_PAUSE", STUDIO_PAUSE},
        {"APP_BUTTON_RF_FF", STUDIO_FF4},           {"APP_BUTTON_RF_RR", STUDIO_RR4},            {"APP_BUTTON_RF_SLOWFWD", STUDIO_SLOW_FWD},
        {"APP_BUTTON_RF_SLOWBACK", STUDIO_SLOW_BACK},
    };
    StudioCamera cam;
    size_t i;
    for (i = 0; i < sizeof(sp) / sizeof(sp[0]); i++) {
        if (str_eq(kind, sp[i].kind)) {
            studio_set_speed(sp[i].speed);
            return 1;
        }
    }
    if (str_eq(kind, "APP_BUTTON_RF_TOSTART") || str_eq(kind, "APP_BUTTON_RF_TOEND")) {
        double a, b;
        studio_set_speed(STUDIO_PAUSE);
        studio_range(&a, &b);
        replay_studio_seek(str_eq(kind, "APP_BUTTON_RF_TOSTART") ? a : b);
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_RF_NEXT") || str_eq(kind, "APP_BUTTON_RF_PREV")) {
        studio_next_clip(str_eq(kind, "APP_BUTTON_RF_NEXT"));
        return 1;
    }
    race_studio_camera_now(&cam);
    if (str_eq(kind, "APP_BUTTON_RF_CUT")) return studio_split(&cam), 1;
    if (str_eq(kind, "APP_BUTTON_RF_COPY")) return studio_copy(&cam), 1;
    if (str_eq(kind, "APP_BUTTON_RF_DELETE")) return studio_delete(), 1;
    if (str_eq(kind, "APP_BUTTON_RF_MOVEFORWARD")) return studio_move(1), 1;
    if (str_eq(kind, "APP_BUTTON_RF_MOVEBACKWARD")) return studio_move(0), 1;
    if (str_eq(kind, "APP_BUTTON_RF_ADDBOOKMARK")) return studio_bookmark_add(), 1;
    if (str_eq(kind, "APP_BUTTON_RF_REMOVEBOOKMARK")) return studio_bookmark_remove(), 1;
    if (str_eq(kind, "APP_BUTTON_RF_REMOVEALLBOOKMARKS")) return studio_bookmark_remove_all(), 1;
    if (str_eq(kind, "APP_BUTTON_RF_NEXTBOOKMARK")) return studio_bookmark_next(1), 1;
    if (str_eq(kind, "APP_BUTTON_RF_PREVBOOKMARK")) return studio_bookmark_next(0), 1;
    if (str_eq(kind, "APP_RF_SAVE_BUTTON")) {
        /* Save (sub_50CBD0): the flag down, the file played written again. */
        replay_studio_save(g_root, 0, 0);
        return 1;
    }
    if (str_eq(kind, "APP_RF_SAVEAS_BUTTON")) {
        /* Save As (sub_50C950): <ReplayDir><name>.Vcr written when it does not exist (then the studio page), else
           REPLAY OVERWRITE CONFIRM. */
        const char *name = textinput_text("APP_RF_SAVEAS_TEXT");
        int r = replay_studio_save(g_root, name, 0);
        if (r < 0) {
            nav_open("REPLAY OVERWRITE CONFIRM");
            return -1;
        }
        textinput_set("APP_RF_SAVEAS_TEXT", "");
        nav_open("REPLAY STUDIO PAGE");
        return -1;
    }
    return 0;
}

/* The right button on a widget (spec_interface_restante 2): the session's grid (APP_UNIQUE_SELBOX_RACEGRID and its
   kinds, sub_4C1130) shows the lap by lap table of the driver of the row under the pointer, a second right press goes
   back to the standings; the profile's name at the top of the MAIN layer (APP_TEXTVALUE_PROFILENAME, sub_4E0600) turns
   the player file's Display Driver Stats over (the menus' showrooms hide their car while it is 1); any other widget:
   nothing. 1 when the class answers it (the game then plays the widget's click sound). */
int apps_right_press(const Gizmo *g, int w, int h, int x, int y) {
    ListKind kind = list_kind(g->kind);
    ListGeom geom;
    if (str_eq(g->kind, "APP_BUTTON_RF_TIMELINE") || str_eq(g->kind, "APP_BUTTON_RF_TIMELINE_POINTER")) {
        /* The time placed as by a release, then Split (sub_50B380, sub_50B670); the class answers without a sound. */
        StudioCamera cam;
        if (!replay_file_active()) return 0;
        studio_place(g, w, x);
        race_studio_camera_now(&cam);
        studio_split(&cam);
        return 2;
    }
    if (str_eq(g->kind, "APP_TEXTVALUE_PROFILENAME")) {
        settings_store("Display Driver Stats", settings_value("Display Driver Stats", 0) != 0.0f ? 0.0f : 1.0f);
        return 1;
    }
    if (kind != LIST_RACEGRID) return 0;
    if (g_lap_slot >= 0) {
        g_lap_slot = -1;
        return 1;
    }
    list_geom(g, attr_of(g), w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    if (point_in(x, y, geom.tx, geom.ty, geom.tw, geom.th)) {
        int index = (g_scroll[kind] * geom.row_h + g_scroll_u[kind] + y - geom.ty) / geom.row_h;
        if (index >= 0 && index < g_row_count && g_rows[index].id >= 0 && g_rows[index].id < 1000) {
            RaceStanding stand[race_field_n()];
            int n = race_standings(stand, race_field_n()), who = g_rows[index].id < n ? stand[g_rows[index].id].ai : -2;
            if (who != -2) g_lap_slot = who < 0 ? 0 : ai_slot(who);
        }
    }
    return 1;
}

/* The wheel on a list: one line (apps_scroll), a scroll box 32 units (sub_503D50 as a landmark). */
void apps_wheel(const Gizmo *g, int h, int dir) {
    ListKind kind = list_kind(g->kind);
    ListGeom geom;
    int w = g->w;
    const Attribute *a = attr_of(g);
    if (!scroll_box(kind)) {
        apps_scroll(g, h, dir);
        return;
    }
    if (w <= 0 && a) w = a->w;
    list_geom(g, a, w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    box_set(kind, &geom, box_pos(kind, &geom) + 32 * dir);
}

void apps_scroll(const Gizmo *g, int h, int rows) {
    ListKind kind = list_kind(g->kind);
    ListGeom geom;
    int w = g->w;
    const Attribute *a = attr_of(g);
    if (kind == LIST_NONE) {
        return;
    }
    if (w <= 0 && a) w = a->w;
    list_geom(g, a, w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    g_scroll[kind] += rows;
    clamp_scroll(kind, &geom);
}

/* The pad's up / down on one list: its selection to the next item row that way (activated as a press on it), kept in
   view; 1 when a row was picked. */
static int move_in_list(const Gizmo *target, int delta) {
    ListKind kind = list_kind(target->kind);
    ListGeom geom;
    int i, at = -1, w, h, moved = 0;
    const Attribute *a = attr_of(target);
    w = target->w > 0 ? target->w : (a ? a->w : 0);
    h = target->h > 0 ? target->h : (a ? a->h : 0);
    list_geom(target, a, w, h, &geom);
    prepare_rows(kind, target, &geom, 1);
    for (i = 0; i < g_row_count; i++) {
        if (g_rows[i].selected) {
            at = i;
            break;
        }
    }
    for (i = at + delta; i >= 0 && i < g_row_count; i += delta) {
        if (g_rows[i].type == ROW_LEAF) {
            Row pick = g_rows[i];
            g_list_moving = 1;
            activate_row(kind, &pick);
            g_list_moving = 0;
            moved = 1;
            break;
        }
    }
    prepare_rows(kind, target, &geom, 0);
    ensure_selected_visible(kind, &geom);
    return moved;
}

int apps_list_move(const Gizmo *g, int delta) {
    ListKind k = g ? list_kind(g->kind) : LIST_NONE;
    if (k == LIST_NONE || k >= LIST_DESC_RFM) return 0;
    return move_in_list(g, delta);
}

void apps_move(const Page *page, int x, int y, int delta) {
    const Gizmo *target = 0;
    int i, w, h;
    const Attribute *a;
    if (!page) {
        return;
    }
    for (i = 0; i < page->gizmo_count; i++) {
        const Gizmo *g = &page->gizmos[i];
        ListKind k = list_kind(g->kind);
        if (k == LIST_NONE || k >= LIST_DESC_RFM) {
            continue;
        }
        a = attr_of(g);
        w = g->w > 0 ? g->w : (a ? a->w : 0);
        h = g->h > 0 ? g->h : (a ? a->h : 0);
        if (!target) {
            target = g;
        }
        if (point_in(x, y, g->x, g->y, w, h)) {
            target = g;
            break;
        }
    }
    if (!target) {
        return;
    }
    move_in_list(target, delta);
}

/* ---- spinners, sliders, checkboxes ---- */

/* Helmet and Nationality of the profile: the helmet list is the image files of HelmetsDir (Config.ini,
   GameData\Helmets by default), named without extension as in the PLR; the nationalities are the flags of
   GameData\Nations (the "_mini" / "_min" icons left out). The choice goes to the PLR keys Helmet= and
   Nationality= of rfvita_options.ini. */
#define PROFILE_NAMES 192

typedef struct NameList {
    int ready;
    int count;
    char names[PROFILE_NAMES][48];
} NameList;

static NameList g_helmets;

static void helmets_invalidate(void) {
    g_helmets.ready = 0;
}
static NameList g_nations;

/* Changed at each change of series: the pictures' files found per subject are looked for again (picture_file,
   draw_track_picture): a flag of the new OptionsFlags, a file the series' archive gives or takes away. */
static unsigned g_series_gen;

/* A change of series (open_mod, once the new rFm's ConfigOverrides are current and its archive chosen; PORTING "Change
   of series (port choice)"). Nothing when the rFm is the one open (the game, sub_4654D0: the same rFm reloads nothing).
   The game's rule, whatever the port's choice: the lists the game reads again at a change of rFm, the talents (*.rcd
   under DriversDir, sub_4654D0 -> sub_464E80), and the flags' folder, read at each picture (OptionsFlags, sub_4D5CE0,
   sub_4E5C10), are forgotten. Port choice ~Series Refresh: what the game read once at its start, or keeps from the series
   left, is let go of and read again from the new one as a start on it would (the game keeps it: spec_reglages E.4): the
   car models (the showroom's loaded again with its new VehiclesDir's vview.scn), the shaders of ShadersDir and every
   program, the menus' sounds of OptionsSounds, the pictures read from the game's folders. In the menus only: no session
   is loaded (race.c leaves the track and its models before the menus). */
static void series_refresh(const Rfm *rfm) {
    static char last[PATH_CAP];
    const char *path = rfm ? rfm->path : "";
    char line[1400], shaders[400], sounds[400];
    int showroom;
    if (str_eq(last, path)) return;
    str_copy(last, sizeof(last), path);
    g_talent_read = 0;
    g_talent_n = 0;
    g_nations.ready = 0;
    g_series_gen++;
    if (!port_on(PORT_SERIES_REFRESH)) return;
    if (race_active() || race_replay_mode_on()) {
        /* never met: the series is chosen in the menus, no session or replay loaded (their models hold programs) */
        apps_log("series: ~Series Refresh: a session is loaded, nothing let go of");
        return;
    }
    showroom = spin_series_refresh();
    shaders_series_reset(shaders, sizeof(shaders));
    sound_series_refresh(sounds, sizeof(sounds));
    ui_pictures_forget();
    movie_widgets_forget();
    snprintf(line, sizeof(line),
             "series: ~Series Refresh, %s: %s; %s; %s; the menus' pictures and animations read again",
             rfm ? rfm->file : "-", showroom ? "the car models let go of, the showroom's loaded again" : "no car model loaded", shaders,
             sounds[0] ? sounds : "the sounds not started yet");
    apps_log(line);
}

static int cmp_name(const void *a, const void *b) {
    return strcasecmp((const char *)a, (const char *)b);
}

static int has_suffix(const char *name, const char *suffix) {
    size_t n = strlen(name), s = strlen(suffix);
    return n >= s && strcasecmp(name + n - s, suffix) == 0;
}

static void scan_names(NameList *list, const char *config_key, const char *fallback, const char *ext, int skip_icons) {
    char rel[128];
    char dir[PATH_CAP];
    char *p;
    uint8_t *data = 0;
    size_t size = 0;
    int fd;
    PlatDirEntry ent;
    list->ready = 1;
    list->count = 0;
    str_copy(rel, sizeof(rel), fallback);
    if (config_key) {
        /* The rFm's ConfigOverrides first (AE86CLUB sets HelmetsDir), then Config.ini (spec_reglages E.4). */
        char value[128];
        (void)data;
        (void)size;
        if (rfm_config_value(g_root, config_key, "", value, sizeof(value)) && value[0]) str_copy(rel, sizeof(rel), value);
    }
    for (p = rel; *p; p++) {
        if (*p == '\\') *p = '/';
    }
    while (p > rel && p[-1] == '/') *--p = 0;
    if (!resolve_from(g_root, rel, dir, sizeof(dir))) {
        return;
    }
    fd = plat_dir_open(dir);
    if (fd < 0) {
        return;
    }
    memset(&ent, 0, sizeof(ent));
    while (plat_dir_read(fd, &ent) > 0 && list->count < PROFILE_NAMES) {
        if (!ent.st.is_dir && has_suffix(ent.name, ext)) {
            char name[48];
            str_copy(name, sizeof(name), ent.name);
            name[strlen(name) - strlen(ext)] = 0;
            if (!skip_icons || (!has_suffix(name, "_mini") && !has_suffix(name, "_min"))) {
                str_copy(list->names[list->count++], sizeof(list->names[0]), name);
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    plat_dir_close(fd);
    qsort(list->names, (size_t)list->count, sizeof(list->names[0]), cmp_name);
}

static NameList *profile_list(const char *kind, const char **key) {
    if (str_eq(kind, "APP_SPINBOX_PROFILE_HELMET")) {
        if (!g_helmets.ready) scan_names(&g_helmets, "HelmetsDir", "GameData/Helmets", ".dds", 0);
        *key = "Helmet";
        return &g_helmets;
    }
    if (str_eq(kind, "APP_SPINBOX_PROFILE_NATIONALITY")) {
        if (!g_nations.ready) scan_names(&g_nations, "OptionsFlags", "GameData/Nations", ".jpg", 1);
        *key = "Nationality";
        return &g_nations;
    }
    return 0;
}

static NameList *names_list(int which) {
    const char *key;
    return profile_list(which ? "APP_SPINBOX_PROFILE_NATIONALITY" : "APP_SPINBOX_PROFILE_HELMET", &key);
}

static int names_count(int which) {
    NameList *list = names_list(which);
    return list ? list->count : 0;
}

static const char *names_at(int which, int index) {
    NameList *list = names_list(which);
    return list && index >= 0 && index < list->count ? list->names[index] : "";
}

static const char *names_key(int which) {
    return which ? "Nationality" : "Helmet";
}

int apps_nation_index(void) {
    const char *now = settings_string("Nationality", "");
    int i, n = names_count(1);
    for (i = 0; i < n; i++) {
        if (strcasecmp(names_at(1, i), now) == 0) return i;
    }
    return 0;
}

static void profile_list_step(NameList *list, const char *key, int dir) {
    const char *now = settings_string(key, "");
    int i, at = -1;
    if (list->count <= 0) {
        return;
    }
    for (i = 0; i < list->count; i++) {
        if (strcasecmp(list->names[i], now) == 0) {
            at = i;
            break;
        }
    }
    at = at < 0 ? (dir > 0 ? 0 : list->count - 1) : (at + dir + list->count) % list->count;
    settings_set_string(key, list->names[at]);
}

static int profile_spin_text(const char *kind, char *out, size_t cap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const Rfm *rfm = current_rfm();
    out[0] = 0;
    if (str_eq(kind, "APP_SPINBOX_PROFILE_SERIES")) {
        str_copy(out, cap, rfm ? rfm->name : "-");
    } else if (str_eq(kind, "APP_SPINBOX_PROFILE_VEHICLE")) {
        /* The vehicle record's description (sub_4D5590, the record's +504, the field the vehicle list shows): the real
           game shows "Academy Racer #12", not "#Number Driver" (21 November 2026 capture). */
        if (car) veh_description(car, out, cap);
        else str_copy(out, cap, "-");
    } else if (str_eq(kind, "APP_SPINBOX_PROFILE_TEAM")) {
        str_copy(out, cap, g_cat->row_pick >= 0 && g_cat->row_pick < g_cat->row_count ? g_cat->rows[g_cat->row_pick].text : "-");
    } else if (str_eq(kind, "APP_DROPDOWNSPINBOX_PLAYERPROFILE")) {
        /* The current profile's name as it is stored, its case kept (sub_4C5530 through +0xC4: "xfg" in the real game,
           21 November 2026 capture); only the entries of the list the box drops are in capitals (sub_4E5700). */
        str_copy(out, cap, g_player);
    } else if (str_eq(kind, "APP_DROPDOWNSPINBOX_CONTROLLERFILE")) {
        str_copy(out, cap, controls_preset_name());
    } else if (str_eq(kind, "APP_SPINBOX_PROFILE_HELMET")) {
        str_copy(out, cap, settings_string("Helmet", "-"));
    } else if (str_eq(kind, "APP_SPINBOX_PROFILE_NATIONALITY")) {
        str_copy(out, cap, settings_string("Nationality", "-"));
    } else {
        str_copy(out, cap, "Default");
    }
    return 1;
}

static void profile_spin_step(const char *kind, int dir) {
    int i, n;
    if (str_eq(kind, "APP_DROPDOWNSPINBOX_PLAYERPROFILE")) {
        /* The next or previous PLR of the list, in a loop (sub_4DE7C0); it is loaded at once. */
        n = profile_scan(g_root);
        if (n > 0) {
            int at = profile_find(g_player);
            at = at < 0 ? 0 : ((at + dir) % n + n) % n;
            if (strcasecmp(profile_name(at), g_player) != 0) load_profile(profile_name(at));
        }
        return;
    }
    if (str_eq(kind, "APP_SPINBOX_PROFILE_SERIES") && g_rfms.count > 0) {
        open_mod((g_rfm + dir + g_rfms.count) % g_rfms.count);
        save_choice();
    } else if (str_eq(kind, "APP_SPINBOX_PROFILE_VEHICLE") && g_cat->visible_count > 0) {
        const CatalogItem *car = content_selected_vehicle(g_cat);
        int at = 0;
        for (i = 0; i < g_cat->visible_count; i++) {
            if (&g_cat->vehicles[g_cat->visible[i]] == car) {
                at = i;
                break;
            }
        }
        at = (at + dir + g_cat->visible_count) % g_cat->visible_count;
        content_select_vehicle(g_cat, g_cat->vehicles[g_cat->visible[at]].path);
        open_ancestors(g_cat->row_pick);
        remember_vehicle();
    } else if (str_eq(kind, "APP_SPINBOX_PROFILE_TEAM") && g_cat->row_count > 0) {
        n = g_cat->row_count;
        for (i = 1; i <= n; i++) {
            int r = ((g_cat->row_pick + dir * i) % n + n) % n;
            if (g_cat->rows[r].team_first >= 0) {
                g_cat->row_pick = r;
                g_cat->vehicle_pick = 0;
                open_ancestors(r);
                remember_vehicle();
                break;
            }
        }
    } else if (str_eq(kind, "APP_DROPDOWNSPINBOX_CONTROLLERFILE")) {
        controls_preset_step(dir);
    } else {
        const char *key = 0;
        NameList *list = profile_list(kind, &key);
        if (list) {
            profile_list_step(list, key, dir);
        }
    }
}

static void spin_texts(const Gizmo *g, char *value, size_t cap) {
    const SettingDef *def;
    if (is_profile_spin(g->kind)) {
        profile_spin_text(g->kind, value, cap);
        return;
    }
    if (garage_is_spinner(g->kind)) {
        garage_spin_text(g->kind, value, cap);
        return;
    }
    def = settings_find(g->kind);
    /* DISPLAY's spinner drawn: the game writes its kept preset again at every such frame (sub_4DACA0, Auto by its rule
       from Config.ini). */
    if (str_eq(g->kind, "APP_SPINBOX_GAMEOPT_BASICDISPLAY")) settings_display_preset_frame(display_keys()->obj_detail, display_keys()->tex_detail);
    if (def) {
        settings_text(def, value, cap);
    } else {
        value[0] = 0;
    }
}

/* What moved the menus' widgets this frame (main.c, apps_input_source): for the log of the spinners whose change acts at
   once on many settings (the BASIC PAGE presets: Basic Controls, Difficulty, Basic Rules, Basic Display, Basic Audio). */
static const char *g_input_source = "?";

void apps_input_source(const char *source) {
    g_input_source = source ? source : "?";
}

static int heavy_key(const char *key) {
    return str_eq(key, "Basic Controls") || str_eq(key, "Difficulty") || str_eq(key, "Basic Rules") || str_eq(key, "Basic Display") ||
           str_eq(key, "Basic Audio");
}

int apps_spinner_heavy(const Gizmo *g) {
    const SettingDef *def;
    if (!g || !is_spinner(g->kind)) return 0;
    def = settings_find(g->kind);
    return def && heavy_key(def->key);
}

static void spin_step(const Gizmo *g, int dir) {
    const SettingDef *def;
    if (is_profile_spin(g->kind)) {
        profile_spin_step(g->kind, dir);
        return;
    }
    if (garage_is_spinner(g->kind)) {
        garage_spin_step(g->kind, dir);
        return;
    }
    def = settings_find(g->kind);
    if (def) {
        float before = settings_get(def);
        settings_step(def, dir);
        if (heavy_key(def->key)) {
            char line[200];
            const Page *pg = nav_page();
            snprintf(line, sizeof(line), "settings: %s %g -> %g on page %s (%s)", def->key, (double)before, (double)settings_get(def),
                     pg ? pg->name : "-", g_input_source);
            glview_log(line);
        }
        /* A force feedback option changed with a session loaded: the devices are made again at the next drive. */
        if (strncmp(def->key, "FFB ", 4) == 0 && race_active()) ffb_settings_touched();
        /* CONTROLS: on the Vita "PS Vita", the port's default bindings (spec 6.1); the game's path loads the device's
           file or its preset (controls_basic). */
        if (str_eq(def->key, "Basic Controls") && settings_get(def) > 0.5f) controls_basic((int)(settings_get(def) + 0.5f));
    }
}

static void press(const Gizmo *g, int frame) {
    str_copy(g_pressed_kind, sizeof(g_pressed_kind), g->kind);
    g_pressed_frame = frame;
    g_pressed_timer = 10;
}

static int pressed_frame(const Gizmo *g) {
    return g_pressed_timer > 0 && str_eq(g_pressed_kind, g->kind) ? g_pressed_frame : -1;
}

/* Garage bars put the value in the white box between the arrows (pair 0..1). Other spinners
   keep the value to the right of the arrows. */
static int value_box(const Attribute *a, int *x0, int *y0, int *x1, int *y1) {
    if (!a || a->offset_count < 4) return 0;
    if (a->offsets[1][1] <= a->offsets[0][1] + 4 || a->offsets[1][0] <= a->offsets[0][0] + 16) return 0;
    *x0 = a->offsets[0][0];
    *y0 = a->offsets[0][1];
    *x1 = a->offsets[1][0];
    *y1 = a->offsets[1][1];
    return 1;
}

/* A spinner's value is translated, whole, before it is measured and drawn (its byte +0x34D, set by the spinners' base
   sub_509270), except the garage's spinners of sub_4C0270 (all but the corners' FL/FR/RL/RR and SYMMETRIC) and the seat's
   two (sub_4C4970), which clear it. */
static int spin_relooked(const char *k) {
    const char *s = strncmp(k, "APP_SPINBOX_GARAGE_", 19) == 0 ? k + 19 : 0;
    if (str_eq(k, "APP_SPINBOX_SEATPOSITION") || str_eq(k, "APP_SPINBOX_SEATHEIGHT")) return 0;
    if (!s) return 1;
    return str_eq(s, "SYMMETRIC") || ((s[0] == 'F' || s[0] == 'R') && (s[1] == 'L' || s[1] == 'R') && strncmp(s, "FRONT", 5) != 0);
}

/* ---- the gear list of a car of more than seven forward gears (the engine's extension; manual "More than seven forward
   gears (an extension of the engine)") ----
   The game's GENERAL page has seven gear spinners (GEARONE to GEARSEVEN) and its object seven gears. A car of more
   gears shows them seven at a time: the spinners are a list of the gears (garage_gear_window), scrolled like the game's
   select boxes. Beside the spinners the theme's own select box bar ("select box small": the column of its picture between
   its arrows, Offset_Pairs 0 and 1 its track, frame 3 its thumb; sub_4FE940 as the landmark of its look), under the game's
   mouse as a select box's (list_pointer): an arrow a gear at the press and, held more than 0.25 s, one more every
   frame; the bar above or under the thumb seven gears; the thumb taken follows the cursor. The wheel over the gears or
   the bar a gear; the pad's d-pad up / down, its right stick and L / R, and the keyboard's arrows, Page Up / Page Down,
   Home and End with the pointer over them (main.c). Each spinner's caption is the gear it shows: a gear of the first
   seven its own spinner's caption, a later one the fourth gear's caption with its number put in. A car of seven gears or
   fewer has no list: the page is the game's. */
typedef struct GearCol {
    int x0, y0, x1, y1;  /* the gear spinners' box, menu units */
    const Attribute *box; /* the theme's select box, 0 without one (the list still scrolls) */
    int rx, ry, rw, rh;  /* the bar: the box picture's column (u, v), drawn at (rx, ry) */
    int u, v;
    int ty, th;          /* its track */
    int top, count;      /* the first gear shown less one, the car's gears */
} GearCol;

static const Gizmo *gear_spinner(const Page *page, int row) {
    int i;
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (garage_gear_row(page->gizmos[i].kind) == row) return &page->gizmos[i];
    }
    return 0;
}

/* The page's gear list when the car's gears scroll, else 0. */
static int gear_col(const Page *page, GearCol *c) {
    int i, any = 0;
    memset(c, 0, sizeof(*c));
    if (!page || !garage_gear_window(&c->top, &c->count)) return 0;
    for (i = 0; i < page->gizmo_count; i++) {
        const Gizmo *g = &page->gizmos[i];
        const Attribute *a;
        int w, h;
        if (!garage_gear_row(g->kind)) continue;
        a = attr_of(g);
        w = g->w > 0 ? g->w : (a ? a->w : 0);
        h = g->h > 0 ? g->h : (a ? a->h : 0);
        if (!any || g->x < c->x0) c->x0 = g->x;
        if (!any || g->y < c->y0) c->y0 = g->y;
        if (!any || g->x + w > c->x1) c->x1 = g->x + w;
        if (!any || g->y + h > c->y1) c->y1 = g->y + h;
        any = 1;
    }
    if (!any) return 0;
    c->box = g_menu ? menu_attribute(g_menu, "select box small") : 0;
    if (c->box && (c->box->frame_count < 4 || c->box->offset_count < 2)) c->box = 0;
    if (c->box) {
        const Attribute *b = c->box;
        int bx = b->offsets[0][0], by = b->offsets[0][1], bw = b->offsets[1][0] - bx, bh = b->offsets[1][1] - by;
        /* The column of the box's picture from 2 units left of its track to 2 right, from 3 units under its top to 3
           over its bottom (the arrows' reach in list_geom), centred on the spinners' height. */
        c->u = bx - 2;
        c->v = 3;
        c->rw = bw + 4;
        c->rh = b->frames[0].h - 6;
        if (c->rw <= 0 || c->rh <= 0 || bh <= 0) {
            c->box = 0;
        } else {
            c->rx = c->x1 + 3;
            c->ry = (c->y0 + c->y1) / 2 - c->rh / 2;
            c->ty = c->ry + by - c->v;
            c->th = bh;
        }
    }
    return 1;
}

/* The thumb's top and height, and its travel. */
static int gear_thumb(const GearCol *c, int *ty, int *th) {
    const FrameInfo *t = &c->box->frames[3];
    int range = c->th - t->h, most = c->count - 7;
    *th = t->h;
    *ty = c->ty + (range > 0 && most > 0 ? (int)((double)c->top / (double)most * (double)range + 0.5) : 0);
    return range;
}

static void gear_bar_draw(const Gizmo *g) {
    const Page *page = nav_page();
    GearCol c;
    int ty, th;
    if (!page || g < page->gizmos || g >= page->gizmos + page->gizmo_count || garage_gear_row(g->kind) != 7) return;
    if (!gear_col(page, &c) || !c.box) return;
    ui_surface_part(c.box->frames[0].surface, c.rx, c.ry, c.rw, c.rh, c.u, c.v);
    gear_thumb(&c, &ty, &th);
    ui_surface(c.box->frames[3].surface, c.rx + 2, ty, c.box->frames[3].w, th);
}

int apps_gear_list_at(const Page *page, int x, int y) {
    GearCol c;
    if (!gear_col(page, &c)) return 0;
    if (point_in(x, y, c.x0, c.y0, c.x1 - c.x0, c.y1 - c.y0)) return 1;
    return c.box && point_in(x, y, c.rx, c.ry, c.rw, c.rh);
}

static struct {
    int arrow, thumb, grab;
} g_gear_ptr;

int apps_gear_bar_pointer(const Page *page, int x, int y, int phase, float held) {
    GearCol c;
    int ty, th, range, most;
    if (!gear_col(page, &c) || !c.box) return 0;
    most = c.count - 7;
    range = gear_thumb(&c, &ty, &th);
    if (phase == APPS_POINTER_PRESS) {
        memset(&g_gear_ptr, 0, sizeof(g_gear_ptr));
        if (!point_in(x, y, c.rx, c.ry, c.rw, c.rh)) return 0;
        if (y < c.ty) {
            garage_gear_scroll(-1);
            g_gear_ptr.arrow = -1;
        } else if (y >= c.ty + c.th) {
            garage_gear_scroll(1);
            g_gear_ptr.arrow = 1;
        } else if (y < ty) {
            garage_gear_scroll(-7);
        } else if (y > ty + th) {
            garage_gear_scroll(7);
        } else {
            g_gear_ptr.thumb = 1;
            g_gear_ptr.grab = y - ty;
        }
        return 1;
    }
    if (phase == APPS_POINTER_HELD) {
        if (g_gear_ptr.thumb && most > 0) {
            int pos = y - g_gear_ptr.grab - c.ty, want;
            if (pos > range) pos = range;
            if (pos < 0) pos = 0;
            want = range > 0 ? (int)((double)pos / (double)range * (double)most + 0.5) : 0;
            garage_gear_scroll(want - c.top);
        } else if (g_gear_ptr.arrow && menumouse_list_repeat(held)) {
            garage_gear_scroll(g_gear_ptr.arrow);
        }
        return 1;
    }
    memset(&g_gear_ptr, 0, sizeof(g_gear_ptr));
    return 1;
}

/* The ordinal's ending after the first digits of a caption ("st" of "1st GEAR", "er" of "1er rapport"), to the next
   space. */
static void caption_ending(const char *caption, char *out, size_t cap) {
    const char *p = caption;
    size_t n = 0;
    while (*p && !isdigit((unsigned char)*p)) p++;
    while (isdigit((unsigned char)*p)) p++;
    while (*p && *p != ' ' && n + 1 < cap) out[n++] = *p++;
    out[n] = 0;
}

/* The caption of the gear a gear spinner shows, when it is not the spinner's own (the gear list scrolled); 0 to keep
   the spinner's. */
static int gear_caption(const Gizmo *g, char *out, size_t cap) {
    const Page *page = nav_page();
    int row = garage_gear_row(g->kind), shown, base = 4, k;
    const Gizmo *src;
    const char *p, *digits;
    char num[16];
    if (!row || !page) return 0;
    shown = garage_gear_shown(g->kind);
    if (shown == row || shown <= 0) return 0;
    if (shown <= 7) {
        src = gear_spinner(page, shown);
        if (!src) return 0;
        str_copy(out, cap, src->caption);
        return 1;
    }
    {
        /* English endings (1st, 2nd, 3rd apart from 4th): 21st, 22nd, 23rd... (not 11th to 13th); the others (1er, 2e;
           1., 2.; 1a, 2a) the fourth's. */
        char e[4][16];
        int english = 1;
        for (k = 0; k < 4; k++) {
            src = gear_spinner(page, k + 1);
            caption_ending(src ? src->caption : "", e[k], sizeof(e[k]));
        }
        for (k = 0; k < 4 && english; k++) {
            int j;
            if (!e[k][0]) english = 0;
            for (j = 0; j < k && english; j++) english = strcasecmp(e[j], e[k]) != 0;
        }
        if (english && (shown % 100 < 11 || shown % 100 > 13) && shown % 10 >= 1 && shown % 10 <= 3) base = shown % 10;
    }
    src = gear_spinner(page, base);
    if (!src) return 0;
    p = src->caption;
    digits = p;
    while (*digits && !isdigit((unsigned char)*digits)) digits++;
    snprintf(num, sizeof(num), "%d", shown);
    if (!*digits) {
        snprintf(out, cap, "%s %s", p, num);
    } else {
        const char *after = digits;
        while (isdigit((unsigned char)*after)) after++;
        snprintf(out, cap, "%.*s%s%s", (int)(digits - p), p, num, after);
    }
    return 1;
}

/* A spinner's caption (the spinners' draw, 0x4FFA20, shared by every spin box and drop-down spin box), in its
   attribute's second font, between Offset_Pairs 2 and 3: justified as Caption2 says when it is exactly "l", "r" or "c"
   (sub_4FF620, without case), right otherwise (the constructor's 1, sub_509270; every spinner of UI.OSC). A spinner
   whose value sits in the box of pairs 0 and 1 (the garage's, sub_4C0270: its mode 0) cuts the caption at the end to
   the width from pair 2 to pair 3 (nothing left: no caption; the large garage spinners, whose pair 3 lies left of pair
   2) and centres it vertically in pairs 2 to 3; the others (mode 2: the profile's, the options') put its top at pair 2
   and draw it whole, "l" meaning right as well while there is a pair 3. Real game, 21 November 2026: CATÉGORIES ...
   NATIONALITÉ, "CHOISIR UN PROFIL", "1er rapport", "Angle de braquage" end against the arrows. */
static void spin_caption(const Gizmo *g, const Attribute *a, int boxed, char *label) {
    const char *font = ui_attr_font(a, 1);
    int x0 = g->x + a->offsets[2][0], y0 = g->y + a->offsets[2][1];
    int x1 = g->x + a->offsets[3][0], y1 = g->y + a->offsets[3][1];
    int just = strcasecmp(g->caption2, "l") == 0 ? 'l' : strcasecmp(g->caption2, "c") == 0 ? 'c' : 'r';
    int tw, th;
    if (boxed) {
        size_t n = strlen(label);
        while (n > 0 && (int)ui_text_width(font, label) > x1 - x0) label[--n] = 0;
        if (!label[0]) return;
        ui_text_place(font, x0, y0, x1, y1, just, 0, label);
        return;
    }
    ui_text_measure(font, label, &tw, &th);
    if (just == 'l') just = 'r';
    ui_text_place(font, x0, y0, x1, y0 + th, just, 0, label);
}

static void draw_spinner(const Gizmo *g, int w, int h, int hover) {
    const Attribute *a = attr_of(g);
    char value[96];
    int frame = pressed_frame(g);
    int label_x = 4, value_x = w / 2;
    int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    int boxed = value_box(a, &bx0, &by0, &bx1, &by1);
    int live = !garage_is_spinner(g->kind) || garage_spin_live(g->kind);
    if (!live && a && a->frame_count > 5) frame = 5;
    else if (frame < 0) frame = hover && a && a->frame_count > 1 ? 1 : 0;
    if (a && frame >= a->frame_count) frame = 0;
    ui_attr_frame(a, frame, g->x, g->y);
    if (!boxed && a && a->offset_count >= 4) {
        value_x = a->offsets[1][0];
        label_x = a->offsets[2][0];
    }
    spin_texts(g, value, sizeof(value));
    if (spin_relooked(g->kind)) {
        const char *t = lang_tr(value);
        if (t != value) str_copy(value, sizeof(value), t);
    }
    if (g->caption[0] || garage_is_spinner(g->kind)) {
        char label[96];
        if (!(garage_is_spinner(g->kind) && (gear_caption(g, label, sizeof(label)) || garage_caption(g->kind, label, sizeof(label))))) {
            str_copy(label, sizeof(label), g->caption);
        }
        str_trim(label);
        if (label[0] && a && a->offset_count >= 4) {
            spin_caption(g, a, boxed, label);
        } else if (label[0]) {
            ui_text_box(ui_attr_font(a, 1), g->x + label_x, g->y, w - label_x, h, 'l', 0, label);
        }
    }
    if (boxed) {
        int bw = bx1 - bx0;
        int bh = by1 - by0;
        int align = 'c';
        if (bh < 8) bh = h;
        if (ui_text_width(ui_attr_font(a, 0), value) > (float)bw - 2.0f) align = 'l';
        ui_clip(g->x + bx0, g->y + by0, bw, bh);
        ui_text_box(ui_attr_font(a, 0), g->x + bx0, g->y + by0, bw, bh, align, 0, value);
        ui_unclip();
    } else {
        ui_clip(g->x + value_x, g->y, w - value_x - 2, h);
        ui_text_box(ui_attr_font(a, 0), g->x + value_x, g->y, w - value_x - 4, h, 'l', 0, value);
        ui_unclip();
    }
}

static int spinner_click(const Gizmo *g, int w, int h, int x, int y) {
    const Attribute *a = attr_of(g);
    int rx = x - g->x;
    int bx0, by0, bx1, by1;
    int start = w / 2 - 30, split = w / 2 - 15, end = w / 2;
    (void)h;
    (void)y;
    if (garage_is_spinner(g->kind) && !garage_spin_live(g->kind)) return 0;
    if (value_box(a, &bx0, &by0, &bx1, &by1)) {
        int ax = a->offsets[3][0];
        if (rx >= ax && rx < bx0) {
            spin_step(g, -1);
            press(g, 3);
            return 1;
        }
        if (rx >= bx1 && rx < w) {
            spin_step(g, 1);
            press(g, 4);
            return 1;
        }
        return 0;
    }
    if (a && a->offset_count >= 4) {
        start = a->offsets[3][0];
        split = a->offsets[0][0];
        end = a->offsets[1][0];
    }
    if (rx >= start && rx < split) {
        spin_step(g, -1);
        press(g, 3);
        return 1;
    }
    if (rx >= split && rx < end) {
        spin_step(g, 1);
        press(g, 4);
        return 1;
    }
    return 0;
}

/* ---- sliders (Generic_Slider and its classes: sub_506F90, sub_500280, sub_5001F0, sub_4FDD00, sub_502120, sub_500350;
   spec_pages_osc 1.5) ----
   The thumb stands on a whole pixel p of the track, 0 <= p <= W: the track runs from the x of the widget's pair 0 to the
   x of its pair 1 (W = their difference), its rows from pair 0's y to pair 1's. The value is min + p / W x (max - min)
   (an integer class: that rounded); each frame the value read gives its pixel, (int)(W x share + 0.5), and when that
   pixel is not the widget's last one it becomes it and the value is written again from it: a value read from a file
   lands on its pixel at the page's first frame. A press inside the widget whose y lies within the track's rows takes
   the thumb, which then follows the cursor's x (clamped to the track); an arrow moves the pixel by one (an integer
   class: the value by one). The garage's basic sliders keep their own value, the garage's when not held, given to the
   garage at the press, at each arrow and at the release (sub_4C0010, sub_4C0110, sub_4C00D0). */
typedef struct SliderState {
    const Gizmo *g;
    int p;       /* the thumb's pixel (+0x124) */
    char held;   /* a press within the track's rows took it (+0x131) */
    char gheld;  /* the garage's: pressed, its value its own until the release (+0x144) */
    float value; /* the garage's: the widget's own value (+0x148) */
} SliderState;

#define SLIDER_STATES 96
static SliderState g_sliders[SLIDER_STATES];
static int g_slider_n;

static SliderState *slider_state(const Gizmo *g) {
    int i;
    for (i = 0; i < g_slider_n; i++) {
        if (g_sliders[i].g == g) return &g_sliders[i];
    }
    if (g_slider_n == SLIDER_STATES) g_slider_n = 0; /* the oldest go first: a page holds 8 sliders at most */
    memset(&g_sliders[g_slider_n], 0, sizeof(g_sliders[0]));
    g_sliders[g_slider_n].g = g;
    if (garage_is_slider(g->kind)) g_sliders[g_slider_n].value = garage_slider_get(g->kind);
    return &g_sliders[g_slider_n++];
}

/* A pair's x and y in the menus' space (the widget's position plus the pair), -1 without it (sub_4FD0C0, sub_4FD130). */
static int pair_x(const Gizmo *g, const Attribute *a, int k) {
    return a && k < a->offset_count ? g->x + a->offsets[k][0] : -1;
}
static int pair_y(const Gizmo *g, const Attribute *a, int k) {
    return a && k < a->offset_count ? g->y + a->offsets[k][1] : -1;
}

/* The track: left, top, right, bottom (pairs 0 and 1). */
static void slider_track(const Gizmo *g, const Attribute *a, int *l, int *t, int *r, int *b) {
    *l = pair_x(g, a, 0);
    *t = pair_y(g, a, 0);
    *r = pair_x(g, a, 1);
    *b = pair_y(g, a, 1);
}

/* The class's range and whether its value is an integer. */
static void slider_range(const Gizmo *g, float *lo, float *hi, int *integer) {
    const SettingDef *def = garage_is_slider(g->kind) ? 0 : settings_find(g->kind);
    *lo = 0.0f;
    *hi = 1.0f;
    *integer = 0;
    if (def) {
        settings_slider_range(def, lo, hi);
        *integer = (def->slider & SLIDER_INT) != 0;
    }
}

static float slider_get(const Gizmo *g, const SliderState *st) {
    const SettingDef *def;
    if (garage_is_slider(g->kind)) return st->value;
    def = settings_find(g->kind);
    return def ? settings_get(def) : 0.0f;
}

/* The value written from the pixel (sub_4FDD00 then sub_5001F0; the Exaggerate Yaw class's sub_4C7480 then its notch,
   sub_4C73E0): by_hand a change of the player's (the rules of a change by hand), else the widget's own refresh. */
static void slider_write(const Gizmo *g, SliderState *st, int by_hand) {
    const Attribute *a = attr_of(g);
    const SettingDef *def = garage_is_slider(g->kind) ? 0 : settings_find(g->kind);
    int l, t, r, b, w;
    float lo, hi, v;
    int integer;
    slider_track(g, a, &l, &t, &r, &b);
    w = r - l;
    if (st->p < 0) st->p = 0;
    else if (l + st->p > r) st->p = r - l;
    slider_range(g, &lo, &hi, &integer);
    if (def && (def->slider & SLIDER_NOTCH)) {
        if (w <= 0) return;
        v = (float)st->p / (float)w * (hi - lo) + lo;
        v = (float)((int)((v - lo) * 40.0f / (hi - lo)) - 20 + 20) * 0.025f * (hi - lo) + lo;
    } else {
        if (w <= 5) return;
        v = (float)st->p / (float)w * (hi - lo) + lo;
        if (integer) v = (float)(int)(v + 0.5f);
    }
    if (garage_is_slider(g->kind)) {
        st->value = v;
    } else if (def && by_hand) {
        settings_set(def, v);
        if (strncmp(def->key, "FFB ", 4) == 0 && race_active()) ffb_settings_touched();
    } else if (def) {
        settings_slider_snap(def, v);
    }
}

/* The frame's refresh (+0xA4, sub_500280): the value's pixel, the value written again when the pixel changed. */
static void slider_refresh(const Gizmo *g, SliderState *st) {
    const Attribute *a = attr_of(g);
    int l, t, r, b, p, integer;
    float lo, hi, share;
    slider_track(g, a, &l, &t, &r, &b);
    slider_range(g, &lo, &hi, &integer);
    if (!(hi - lo > 0.0f)) {
        st->p = 0;
        return;
    }
    share = (slider_get(g, st) - lo) / (hi - lo);
    /* In the x87 unit's single precision, as the game's display runs it (0.7 on 145 pixels: 101.5 + 0.5, pixel 102). */
    p = (int)((float)(r - l) * share + 0.5f);
    if (p != st->p) {
        st->p = p;
        slider_write(g, st, 0);
    }
}

/* The cursor's x taken by a held thumb (sub_5020C0). */
static void slider_follow(const Gizmo *g, SliderState *st, int x, int by_hand) {
    int l, t, r, b;
    slider_track(g, attr_of(g), &l, &t, &r, &b);
    if (!st->held || st->p == x - l) return;
    st->p = x - l;
    slider_write(g, st, by_hand);
}

/* The garage's basic slider gives its value to the garage (sub_5B8C10: every basic setting computed again). */
static void slider_garage_apply(const Gizmo *g, const SliderState *st) {
    garage_slider_set(g->kind, st->value);
}

/* A press inside the widget (sub_502120; the garage's sub_4C0010): the thumb taken when the press's y lies within the
   track's rows, then at the cursor's x. */
static int slider_press(const Gizmo *g, int x, int y) {
    SliderState *st = slider_state(g);
    int l, t, r, b;
    slider_track(g, attr_of(g), &l, &t, &r, &b);
    if (garage_is_slider(g->kind)) {
        if (!garage_slider_live()) return 1;
        slider_garage_apply(g, st);
        st->gheld = 1;
    }
    st->held = (char)(y >= t && y <= b);
    slider_follow(g, st, x, 1);
    return 1;
}

/* The release (sub_4FDDB0; the garage's sub_4C00D0: its value given to the garage). */
static void slider_release(const Gizmo *g) {
    SliderState *st = slider_state(g);
    st->held = 0;
    if (garage_is_slider(g->kind) && st->gheld && garage_slider_live()) {
        slider_garage_apply(g, st);
        st->gheld = 0;
    }
}

/* An arrow (sub_500350; the garage's sub_4C0110). The game gives the keys only to the widget holding the keyboard (a
   text box), so its sliders never see them; the port's pad moves the slider under its cursor this way, by one pixel
   for a class without arrow keys. */
static void slider_arrow(const Gizmo *g, int dir) {
    SliderState *st = slider_state(g);
    const SettingDef *def = garage_is_slider(g->kind) ? 0 : settings_find(g->kind);
    float lo, hi;
    int integer;
    slider_range(g, &lo, &hi, &integer);
    if (garage_is_slider(g->kind)) {
        if (!garage_slider_live()) return;
        st->p += dir;
        slider_write(g, st, 1);
        slider_garage_apply(g, st);
        return;
    }
    if (!def) return;
    if (integer) {
        settings_set(def, settings_get(def) + (float)dir);
        slider_refresh(g, st);
        return;
    }
    st->p += dir;
    slider_write(g, st, 1);
}

/* The page shown (+0xA0, sub_4FDCC0): the pixel back to 0 unless the class keeps it; the garage's value read again
   (sub_4E22C0). */
static void slider_page_shown(const Gizmo *g) {
    SliderState *st = slider_state(g);
    const SettingDef *def = garage_is_slider(g->kind) ? 0 : settings_find(g->kind);
    st->held = 0;
    if (garage_is_slider(g->kind)) {
        st->value = garage_slider_get(g->kind);
        st->gheld = 0;
    } else if (!def || !(def->slider & SLIDER_KEEP)) {
        st->p = 0;
    }
}

static void draw_slider(const Gizmo *g, int w, int h, int hover) {
    const Attribute *a = attr_of(g);
    const SettingDef *def = settings_find(g->kind);
    SliderState *st = slider_state(g);
    char value[32];
    int garage = garage_is_slider(g->kind), thumb = 1;
    int l, t, r, b;
    if (str_eq(g->kind, "APP_SLIDER_FORCEFEEDBACKSTRENGTH")) {
        /* The strength slider's refresh, each frame it is shown (sub_4DF100): its value written to FFB Gain and the signs
           of input max and pull factor, the force feedback's options marked as changed in a session (cleared in the
           main menus). */
        settings_ffb_strength_apply();
        ffb_settings_mark(race_active());
    }
    /* The frame's refresh, then the class's text (+0xB0): the garage's value the garage's while not held. */
    slider_refresh(g, st);
    if (garage) {
        /* sub_4BFF80: while the setup is custom, "Custom", the thumb hidden (+0x130) and the widget's value 0.5, held or
           not: the first press gives the garage that 0.5 (sub_4C0010), so the other three rows show their thumbs at the
           garage's values (0.5 unless the setup's [BASIC] said otherwise) once the flag is cleared. */
        if (garage_slider_text(g->kind, value, sizeof(value))) {
            thumb = 0;
            st->value = 0.5f;
        } else if (!st->gheld) {
            st->value = garage_slider_get(g->kind);
        }
    } else if (def) {
        if (def->slider & SLIDER_NOTCH) {
            float lo, hi, v = settings_get(def);
            settings_slider_range(def, &lo, &hi);
            if (hi > lo) {
                float n = (float)((int)((v - lo) * 40.0f / (hi - lo)) - 20 + 20) * 0.025f * (hi - lo) + lo;
                if (n != v) settings_slider_snap(def, n);
            }
        }
        settings_text(def, value, sizeof(value));
    } else {
        value[0] = 0;
    }
    ui_attr_frame(a, hover && a && a->frame_count > 2 ? 1 : 0, g->x, g->y);
    slider_track(g, a, &l, &t, &r, &b);
    {
        /* The bar: frame 2's picture from its left, from the widget's left edge to the thumb's middle (the pixel plus the
           track's start), the frame's height; then the thumb, frame 3, centred on its pixel and on the track's rows. */
        int fill = st->p + (l > g->x ? l - g->x : 0);
        if (fill > 0 && !thumb) {
            /* Without its thumb the bar spans the value's share of the whole widget, less 2 (sub_506F90). */
            float share = fill > 1 && r > l ? (float)st->p / (float)(r - l) : 0.0f;
            fill = (int)(share * (float)w + 0.5f) - 2;
        }
        if (fill > 0 && a && a->frame_count > 2) {
            const FrameInfo *f = &a->frames[2];
            ui_surface_part(f->surface, g->x, g->y, fill, f->h, f->x, f->y);
        }
        if (thumb && a && a->frame_count > 3) {
            const FrameInfo *k = &a->frames[3];
            int kx = st->p - k->w / 2 + l;
            int ky = t - (k->h - b + t) / 2;
            ui_surface(k->surface, kx, ky, k->w, k->h);
        }
    }
    if (g->caption[0]) {
        /* Caption1 in Font1: right-justified ending at pair 5 when the widget has it, else left at pair 2, its top at the
           pair's y. */
        const char *font = ui_attr_font(a, 0);
        int tw, th, x5 = pair_x(g, a, 5);
        ui_text_measure(font, g->caption, &tw, &th);
        if (x5 >= 0) {
            ui_text_place(font, x5 - tw, pair_y(g, a, 5), x5, pair_y(g, a, 5), 'r', 0, g->caption);
        } else {
            int x2 = pair_x(g, a, 2), y2 = pair_y(g, a, 2);
            ui_text_place(font, x2, y2, x2 + tw, y2, 'l', 0, g->caption);
        }
    }
    if (value[0]) {
        /* The value in Font2: centred between pairs 3 and 4, at pair 3's left within the widget's bottom right without
           pair 4, at the widget's right edge without pair 3. */
        const char *font = ui_attr_font(a, 1);
        int x3 = pair_x(g, a, 3);
        if (x3 >= 0 && pair_x(g, a, 4) >= 0) {
            ui_text_place(font, x3, pair_y(g, a, 3), pair_x(g, a, 4), pair_y(g, a, 4), 'c', 0, value);
        } else if (x3 >= 0) {
            ui_text_place(font, x3, pair_y(g, a, 3), g->x + w, g->y + h, 'l', 0, value);
        } else {
            int tw, th;
            ui_text_measure(font, value, &tw, &th);
            ui_text_place(font, g->x + w, g->y, g->x + w + tw, g->y + th, 'l', 0, value);
        }
    }
}

/* The session switches only follow their setting in a race weekend; any other mode shows them locked and empty. */
static int check_locked(const char *kind) {
    return strncmp(kind, "APP_CHECKBOX_RUN", 16) == 0 && g_game_mode != GAME_MODE_GRANDPRIX;
}

static void draw_check(const Gizmo *g, int w, int h, int hover) {
    const Attribute *a = attr_of(g);
    const SettingDef *def = settings_find(g->kind);
    int on = def && settings_get(def) > 0.5f;
    int frame = on ? 0 : (hover && a && a->frame_count > 2 ? 2 : 1);
    if (check_locked(g->kind)) {
        frame = a && a->frame_count > 2 ? 2 : 1;
    }
    ui_attr_frame(a, frame, g->x, g->y);
    if (g->caption[0]) {
        char label[96];
        str_copy(label, sizeof(label), g->caption);
        ui_text_box(ui_attr_font(a, 0), g->x - (int)ui_text_width(ui_attr_font(a, 0), str_trim(label)) - 6, g->y, w, h, 'l', 0, label);
    }
}

int apps_adjust(const Gizmo *g, int dir) {
    if (is_spinner(g->kind)) {
        spin_step(g, dir);
        press(g, dir < 0 ? 3 : 4);
        return 1;
    }
    if (is_slider(g->kind)) {
        slider_arrow(g, dir);
        return 1;
    }
    if (str_eq(g->kind, "TEXTINPUT_GARAGE_SAVEFILE")) {
        garage_name_step(dir);
        return 1;
    }
    return 0;
}

/* ---- Generic_Text_Box (sub_509100; its lines sub_4FE9B0 then sub_5064E0, its drawing sub_502950, its drag sub_502B60;
   spec_pages_osc 1.4) ----
   Caption1 names a text file of the menus' folder; its text is cut into lines that fit the width from pair 0's x to
   pair 1's in Font1: the text since the line's start is measured at each space or line feed (that character included)
   and, wider than the box, the line ends before the word, which starts the next one; a line feed ends the line after
   it. Each line goes in its row from pair 0's y, one measured line height apart, between pair 0's x and pair 1's:
   centred when Caption2 is exactly "c", right-justified when it is exactly "r", else on the left; a row past pair 1's
   y is not drawn. Held by the mouse, the box scrolls a line for each 10 units the cursor moves up or down. None of the
   installed OSC files has one. */
#define TEXTBOX_LINES 256
typedef struct TextBoxState {
    const Gizmo *g;
    int first;   /* the first line shown (+0x144) */
    int last_y;  /* the cursor's y when it last scrolled (+0x14C) */
    char held;   /* pressed (+0x154) */
} TextBoxState;
static TextBoxState g_textbox[8];

static TextBoxState *textbox_state(const Gizmo *g) {
    int i, free_slot = -1;
    for (i = 0; i < 8; i++) {
        if (g_textbox[i].g == g) return &g_textbox[i];
        if (!g_textbox[i].g && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) free_slot = 0;
    memset(&g_textbox[free_slot], 0, sizeof(g_textbox[0]));
    g_textbox[free_slot].g = g;
    return &g_textbox[free_slot];
}

/* The lines' starts and lengths in the text; their count. */
static int textbox_lines(const char *font, const char *text, int width, int *start, int *len) {
    int n = 0, line = 0, word = 0, i, size = (int)strlen(text);
    char probe[1024];
    for (i = 0; i < size && n < TEXTBOX_LINES; i++) {
        char c = text[i];
        if (c == ' ' || c == '\n') {
            int m = i + 1 - line, tw, th;
            if (m > (int)sizeof(probe) - 1) m = (int)sizeof(probe) - 1;
            memcpy(probe, text + line, (size_t)m);
            probe[m] = 0;
            ui_text_measure(font, probe, &tw, &th);
            if (tw > width) {
                start[n] = line;
                len[n++] = word - line;
                line = word;
            }
            if (c == '\n' && n < TEXTBOX_LINES) {
                start[n] = line;
                len[n++] = i + 1 - line;
                line = i + 1;
            }
            word = i + 1;
        }
        if (i == size - 1 && n < TEXTBOX_LINES) {
            /* The last character: the rest of the text ends the last line, whatever its width. */
            start[n] = line;
            len[n++] = size - line;
        }
    }
    return n;
}

static void draw_text_box_widget(const Gizmo *g) {
    const Attribute *a = attr_of(g);
    const char *font = ui_attr_font(a, 0);
    const char *text = g->caption[0] ? template_text(g->caption) : 0;
    TextBoxState *st = textbox_state(g);
    static int start[TEXTBOX_LINES], len[TEXTBOX_LINES];
    int x0 = pair_x(g, a, 0), y0 = pair_y(g, a, 0), x1 = pair_x(g, a, 1), y1 = pair_y(g, a, 1), n, k, lh, tw;
    int just = strcmp(g->caption2, "c") == 0 ? 'c' : strcmp(g->caption2, "r") == 0 ? 'r' : 'l';
    if (a && a->frame_count) ui_attr_frame(a, 0, g->x, g->y);
    if (!text) return;
    n = textbox_lines(font, text, x1 - x0, start, len);
    ui_text_measure(font, "A", &tw, &lh);
    if (st->first > n - (lh > 0 ? (y1 - y0) / lh : 0) / 2) st->first = n - (lh > 0 ? (y1 - y0) / lh : 0) / 2;
    if (st->first < 0) st->first = 0;
    for (k = st->first; k < n; k++) {
        char line[1024];
        int m = len[k] < (int)sizeof(line) - 1 ? len[k] : (int)sizeof(line) - 1, y = (k - st->first) * lh + y0;
        if (y + lh > y1 || y < y0) break;
        memcpy(line, text + start[k], (size_t)m);
        line[m] = 0;
        while (m > 0 && (line[m - 1] == '\n' || line[m - 1] == '\r')) line[--m] = 0;
        ui_text_place(font, x0, y, x1, y + lh, just, 0, line);
    }
}

/* The game's mouse on a text box (sub_502B60 each frame while held): a line up or down for each 10 units. */
static void text_box_pointer(const Gizmo *g, int y, int phase) {
    TextBoxState *st = textbox_state(g);
    if (phase == APPS_POINTER_PRESS) {
        st->held = 1;
        st->last_y = y;
    } else if (phase == APPS_POINTER_HELD && st->held) {
        if (st->last_y - y > 10) st->first++;
        else if (st->last_y - y < -10) st->first--;
        st->last_y = y;
    } else if (phase == APPS_POINTER_RELEASE) {
        st->held = 0;
    }
}

/* ---- drawing entry ---- */

static void draw_frame_basic(const Gizmo *g, int hover) {
    const Attribute *a = attr_of(g);
    if (a && a->frame_count) {
        int frame = hover && a->frame_count > 1 ? 1 : 0;
        if (pressed_frame(g) >= 0 && a->frame_count > 2) frame = 2;
        ui_attr_frame(a, frame, g->x, g->y);
    }
}

/* align 'b': a button's caption (the toggles and the APP_Button_* classes: centred, or at the first Offset_Pair); 'l',
   'c', 'r': a text widget's (the APP_TextValue_* classes are built on Generic_Text_Align_Left, sub_508B10 with 1). */
static void draw_caption(const Gizmo *g, int w, int h, int hover, const char *text, int align) {
    const Attribute *a = attr_of(g);
    const char *font = ui_attr_font(a, hover ? 1 : 0);
    char label[128];
    str_copy(label, sizeof(label), text);
    if (align == 'b') ui_caption_button(a, font, g->x, g->y, w, h, 0, str_trim(label));
    else ui_caption_text(a, font, g->x, g->y, w, h, align, 0, str_trim(label));
}

/* The text of a text value (APP_TextValue_*, APP_Text_RF_*) is looked up again, whole, in the dictionary at each draw:
   the mark its class's constructor sets (sub_508B10, +0x12C; spec_langue 5), all classes but the garage's telemetry, the
   statistics lists and RF_Status. */
static int value_relooked(const char *k) {
    static const char *const plain[] = {"CAREERSTATS", "LASTYEARGRIDPOS", "LASTYEARRESULTS", "DRIVERSTATS", "PLAYERTRACKSTATS",
                                        "TEAMSTATS", "TRACKSTATS"};
    static const char *const tele[] = {"TIRETEMPS", "TIREPRESSURE", "BRAKETEMP", "BRAKEWEAR"};
    const char *s, *g;
    size_t i;
    if (strncmp(k, "APP_TEXT_RF_", 12) == 0) return !str_eq(k + 12, "STATUS");
    if (strncmp(k, "APP_TEXTVALUE_", 14) != 0) return 0;
    s = k + 14;
    for (i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) {
        if (str_eq(s, plain[i])) return 0;
    }
    if (strncmp(s, "GARAGE", 6) == 0) {
        g = s + 6;
        if (str_eq(g, "WATERTEMP") || str_eq(g, "OILTEMP")) return 0;
        if ((g[0] == 'F' || g[0] == 'R') && (g[1] == 'L' || g[1] == 'R')) {
            for (i = 0; i < sizeof(tele) / sizeof(tele[0]); i++) {
                if (str_eq(g + 2, tele[i])) return 0;
            }
        }
    }
    return 1;
}

static void draw_value(const Gizmo *g, int w, int h, const char *text, int align) {
    draw_caption(g, w, h, 0, value_relooked(g->kind) ? lang_tr(text) : text, align);
}

/* Live input gauges of the controller pages: steering fills sideways from the centre, pedals fill upwards. */
static void draw_input_test(const Gizmo *g, const char *what) {
    const Attribute *a = attr_of(g);
    const ControlState *cs = controls_last();
    int fw = 24, fh = 40;
    unsigned fill = RGBA8(255, 170, 40, 220);
    if (a && a->frame_count) {
        fw = a->frames[0].w;
        fh = a->frames[0].h;
        ui_attr_frame(a, 0, g->x, g->y);
    }
    if (str_eq(what, "STEERING")) {
        float s = cs->value[CTL_STEER_RIGHT] - cs->value[CTL_STEER_LEFT];
        int half = fw / 2;
        int len = (int)(half * (s < 0 ? -s : s));
        ui_rect(s < 0 ? g->x + half - len : g->x + half, g->y + fh / 2 - 3, len, 6, fill);
    } else {
        float v = str_eq(what, "THROTTLE") ? cs->value[CTL_ACCELERATE] : str_eq(what, "BRAKE") ? cs->value[CTL_BRAKE] : cs->value[CTL_CLUTCH];
        int len = (int)(fh * v);
        ui_rect(g->x + 2, g->y + fh - len, fw - 4, len, fill);
    }
}

/* Caption1 is a suffix to the track's .gdb stem in the .gdb's own folder ("thmb.tga" -> <stem>Thmb.tga); missing files draw nothing. */
/* A track's picture of the menus (APP_PICTURE_TRACKDEPENDENT's Caption1: "thmb.tga", "mini.tga"...): the file <the GDB's
   name><caption> beside its GDB, found without case; 0 when there is none. */
static int track_picture_path(const CatalogItem *track, const char *caption, char *out, size_t cap) {
    char dir[PATH_CAP];
    char name[160];
    out[0] = 0;
    if (!track || !caption || !caption[0]) return 0;
    parent_of(track->path, dir, sizeof(dir));
    snprintf(name, sizeof(name), "%s%s", track->stem, caption);
    return find_ci(dir, name, out, cap);
}

int apps_track_picture(const char *caption, char *out, size_t cap) {
    return track_picture_path(content_selected_track(g_cat), caption, out, cap);
}

static void draw_track_picture(const Gizmo *g, int w, int h) {
    static struct {
        char key[320];
        char path[PATH_CAP];
    } cache[4];
    static int next;
    static unsigned gen;
    const CatalogItem *track = content_selected_track(g_cat);
    char key[320];
    int i;
    if (!track || !g->caption[0] || w <= 0 || h <= 0) {
        return;
    }
    if (gen != g_series_gen) {
        /* another series: its archive may give or take a track's picture */
        memset(cache, 0, sizeof(cache));
        gen = g_series_gen;
    }
    snprintf(key, sizeof(key), "%s|%s", track->path, g->caption);
    for (i = 0; i < 4 && strcmp(cache[i].key, key) != 0; i++) {
    }
    if (i == 4) {
        i = next;
        next = (next + 1) % 4;
        str_copy(cache[i].key, sizeof(cache[i].key), key);
        if (!track_picture_path(track, g->caption, cache[i].path, sizeof(cache[i].path))) cache[i].path[0] = 0;
    }
    if (cache[i].path[0]) {
        ui_picture_file(cache[i].path, g->x, g->y, w, h);
    }
}

/* The file of a picture gizmo, found once per subject (the car, the rFm, the nationality) and kept (16 last asked):
   - APP_PICTURE_GAMEICONDISPLAY: GamesDir\<rFm>.tga; APP_PICTURE_GAMEEXAMPLEDISPLAY: GamesDir\<rFm>_logo.tga
     (sub_4C6870; without the file the game shows DFCarIcon.bmp, a picture this installation does not have);
   - APP_PICTURE_TEAMPARENTDIRECTORYDEPENDENT: <folder above the VEH's>\<that folder's name><Caption1> (logo.tga);
   - APP_PICTURE_TEAMTHEMEDDISPLAY: <VEH folder>\<VEH name><Caption1> (team.tga, number.tga, drvr.tga, helmet.tga);
   - APP_PICTURE_FLAGICONDISPLAY: OptionsFlags\<Nationality>.jpg;
   - APP_PICTURE_TEAMTHEMEMAINBACKGROUND: <VEH folder>\<its Manufacturer>MainBK.jpg (sub_4D1500: the VEH's folder, then the
     record's Manufacturer, +632, then "MainBK.jpg"; none installed).
   The rules of the vehicles' pictures come from the files installed (M). "" when there is no file. */
static const char *picture_file(const Gizmo *g) {
    static struct {
        char key[400];
        char path[PATH_CAP];
        unsigned stamp;
    } cache[16];
    static unsigned stamp, gen;
    const char *k = g->kind;
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const Rfm *rfm = current_rfm();
    char key[400], dir[PATH_CAP], name[160];
    int i, slot = 0;
    if (gen != g_series_gen) {
        /* another series: the flags of its OptionsFlags, the files its archive gives or takes */
        memset(cache, 0, sizeof(cache));
        gen = g_series_gen;
    }
    if (str_eq(k, "APP_PICTURE_GAMEICONDISPLAY") || str_eq(k, "APP_PICTURE_GAMEEXAMPLEDISPLAY")) {
        if (!rfm) return "";
        snprintf(key, sizeof(key), "%s|%s", k, rfm->stem);
    } else if (str_eq(k, "APP_PICTURE_FLAGICONDISPLAY")) {
        snprintf(key, sizeof(key), "%s|%s", k, settings_string("Nationality", ""));
    } else if (str_eq(k, "APP_PICTURE_TEAMTHEMEMAINBACKGROUND")) {
        if (!car) return "";
        snprintf(key, sizeof(key), "%s|%s", k, car->path);
    } else {
        if (!car || !g->caption[0]) return "";
        snprintf(key, sizeof(key), "%s|%s|%s", k, g->caption, car->path);
    }
    for (i = 0; i < 16; i++) {
        if (str_eq(cache[i].key, key)) {
            cache[i].stamp = ++stamp;
            return cache[i].path;
        }
        if (cache[i].stamp < cache[slot].stamp) slot = i;
    }
    str_copy(cache[slot].key, sizeof(cache[slot].key), key);
    cache[slot].stamp = ++stamp;
    cache[slot].path[0] = 0;
    dir[0] = name[0] = 0;
    if (str_eq(k, "APP_PICTURE_GAMEICONDISPLAY") || str_eq(k, "APP_PICTURE_GAMEEXAMPLEDISPLAY")) {
        rfm_games_dir(g_root, dir, sizeof(dir));
        snprintf(name, sizeof(name), "%s%s.tga", rfm->stem, str_eq(k, "APP_PICTURE_GAMEEXAMPLEDISPLAY") ? "_logo" : "");
    } else if (str_eq(k, "APP_PICTURE_FLAGICONDISPLAY")) {
        char rel[128], *p;
        const char *nat = settings_string("Nationality", "");
        size_t n;
        rfm_config_value(g_root, "OptionsFlags", "GameData\\Nations\\", rel, sizeof(rel));
        for (p = rel; *p; p++) {
            if (*p == '\\') *p = '/';
        }
        n = strlen(rel);
        while (n > 0 && rel[n - 1] == '/') rel[--n] = 0;
        if (!nat[0] || !resolve_from(g_root, rel, dir, sizeof(dir))) dir[0] = 0;
        snprintf(name, sizeof(name), "%s.jpg", nat);
    } else if (str_eq(k, "APP_PICTURE_TEAMTHEMEMAINBACKGROUND")) {
        parent_of(car->path, dir, sizeof(dir));
        snprintf(name, sizeof(name), "%sMainBK.jpg", content_field(car, "Manufacturer"));
    } else if (str_eq(k, "APP_PICTURE_TEAMPARENTDIRECTORYDEPENDENT")) {
        char vdir[PATH_CAP];
        const char *base;
        parent_of(car->path, vdir, sizeof(vdir));
        parent_of(vdir, dir, sizeof(dir));
        base = strrchr(dir, '/');
        snprintf(name, sizeof(name), "%s%s", base ? base + 1 : dir, g->caption);
    } else {
        parent_of(car->path, dir, sizeof(dir));
        snprintf(name, sizeof(name), "%s%s", car->stem, g->caption);
    }
    if (dir[0] && name[0] && !find_ci(dir, name, cache[slot].path, sizeof(cache[slot].path))) cache[slot].path[0] = 0;
    return cache[slot].path;
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* ---- the career's gains and totals (spec_carriere 2, 3) ---- */

/* The mode's pair (sub_4712D0): 2 and 3 "Single", 4 "Career", 5 "Multi", else none (-1). which: 0 pole, 1 win, 2 points. */
static int pay_pair(int which) {
    int g = g_game_mode == GAME_MODE_QUICKRACE || g_game_mode == GAME_MODE_GRANDPRIX ? 0 : g_game_mode == GAME_MODE_CHAMPIONSHIP ? 1
          : g_game_mode == GAME_MODE_MULTIPLAYER ? 2 : -1;
    if (g < 0) return -1;
    return (which == 0 ? CAREER_PAY_POLE_SINGLE : which == 1 ? CAREER_PAY_WIN_SINGLE : CAREER_PAY_POINTS_SINGLE) + g;
}

static void pay(int pair, float v) {
    if (pair >= 0 && g_career.path[0]) career_pay(&g_career, pair, v);
}

/* A car's strength (sub_4713E0): a = AI Driver Strength (CURNT) / 100, f = 1 + (a - 1) / (1 - 70 x 0.005) with the
   option's minimum 70; x the cube of q, its maximum power over mass (+14332, read at the moment of the reward) over the
   player's car's (q = 1 without a player's value); at most 1.5 unless the car took the flag. */
static float car_force(const SeasonCar *c, float player_power) {
    float a = settings_value("AI Driver Strength", 95.0f) * 0.01f;
    float f = 1.0f + (a - 1.0f) / (1.0f - 70.0f * 0.005f), q = player_power > 0 ? c->power / player_power : 1.0f;
    f *= q * q * q;
    if (c->status != 1 && f > 1.5f) f = 1.5f;
    return f;
}

/* The player's car among the session's cars, -1 without. */
static int player_car(const SeasonCar *cars, const int *ai_of, int n) {
    int c;
    for (c = 0; c < n; c++) {
        if (ai_of[c] < 0 && cars[c].place > 0) return c;
    }
    return -1;
}

/* The race's gain (sub_4721B0): r the player's share of the driving; S = 0.01 + the strengths of the cars placed behind
   him, C = 0.1 + their number; the win W = r S x 128 (first) or x 32, then the points P = pts S r 192 / C. */
static void race_gain(const SeasonCar *cars, int n, int me, float r, float *W, float *P) {
    float S = 0.01f, C;
    int c, behind = 0;
    for (c = 0; c < n; c++) {
        if (c != me && cars[c].place > cars[me].place) {
            S += car_force(&cars[c], cars[me].power);
            behind++;
        }
    }
    C = 0.1f + (float)behind;
    *W = r * S * (cars[me].place == 1 ? 128.0f : 32.0f);
    *P = season_points(cars, n, me, 7, 0) * S * r * 192.0f / C;
}

/* Test log: each car's maximum power over mass (+14332, W/kg) and strength, in the order of the slots. */
static void log_powers(const SeasonCar *cars, int n, int me) {
    char line[600];
    size_t at;
    int c;
    at = (size_t)snprintf(line, sizeof(line), "career: power/mass and strength by slot:");
    for (c = 0; c < n && at < sizeof(line) - 24; c++)
        at += (size_t)snprintf(line + at, sizeof(line) - at, " P%d %.1f %.3f%s", cars[c].place, cars[c].power, car_force(&cars[c], cars[me].power),
                               c == me ? "*" : "");
    apps_log(line);
}

static void reward_race(void) {
    SeasonCar cars[GAME_SLOTS];
    int ai_of[GAME_SLOTS], n = race_season_cars(cars, ai_of, GAME_SLOTS), me = player_car(cars, ai_of, n);
    float r = race_drive_share(), W, P;
    if (me >= 0) log_powers(cars, n, me);
    if (me < 0 || r < 0) return;
    lookups_set();
    race_gain(cars, n, me, r, &W, &P);
    pay(pay_pair(1), W);
    pay(pay_pair(2), P);
    {
        char line[200];
        snprintf(line, sizeof(line), "career: race gain, place %d of %d, r %.3f, W %.2f, P %.2f -> experience %d, credits %d", cars[me].place, n, r, W,
                 P, g_career.experience, g_career.money);
        apps_log(line);
    }
}

/* The qualifying's gain (sub_472050): S the strengths behind, Fq + 1 / field for each of them with a time; the pole
   V = S r x 32, else S Fq r x 8. */
static float qual_gain(const SeasonCar *cars, int n, int me, float r) {
    float S = 0, Fq = 0;
    int c;
    for (c = 0; c < n; c++) {
        if (c == me || cars[c].place <= cars[me].place) continue;
        S += car_force(&cars[c], cars[me].power);
        if (cars[c].best > 0) Fq += 1.0f / (float)n;
    }
    return cars[me].place == 1 ? S * r * 32.0f : S * Fq * r * 8.0f;
}

static void reward_qual(void) {
    SeasonCar cars[GAME_SLOTS];
    int ai_of[GAME_SLOTS], n = race_season_cars(cars, ai_of, GAME_SLOTS), me = player_car(cars, ai_of, n);
    float r = race_drive_share();
    if (me < 0 || r < 0 || n <= 0) return;
    pay(pay_pair(0), qual_gain(cars, n, me, r));
    {
        char line[160];
        snprintf(line, sizeof(line), "career: qualifying gain, place %d of %d, r %.3f, V %.2f -> experience %d, credits %d", cars[me].place, n, r,
                 qual_gain(cars, n, me, r), g_career.experience, g_career.money);
        apps_log(line);
    }
}

/* Test only ("gaintest"): the worked examples of spec_carriere 2.12 (10 cars of one model, r = 1, scoring 10-8-6-5-4-3-2-1
   of the series' lookup, multipliers 1) computed by the code above, rounded as the game does. */
void apps_test_gains(void (*log)(const char *line)) {
    SeasonCar cars[10];
    char line[300];
    float W, P;
    int c, me;
    lookups_set();
    memset(cars, 0, sizeof(cars));
    for (c = 0; c < 10; c++) {
        cars[c].place = c + 1;
        cars[c].laps = 10;
        cars[c].status = 1;
        cars[c].best = 90.0f + (float)c;
        str_copy(cars[c].cls, sizeof(cars[c].cls), "A");
    }
    for (me = 2; me >= 0; me -= 2) {
        race_gain(cars, 10, me, 1.0f, &W, &P);
        snprintf(line, sizeof(line), "gaintest: race place %d strength %.3f: W %.2f -> %d, P %.2f -> %d; qualifying %.2f -> %d", me + 1,
                 car_force(&cars[0], cars[me].power), W, career_round(W), P, career_round(P), qual_gain(cars, 10, me, 1.0f), career_round(qual_gain(cars, 10, me, 1.0f)));
        log(line);
    }
    snprintf(line, sizeof(line), "gaintest: season of 6 races, alone before 9 of strength 1: %d; lap of 90 s: %d; round(12.5) %d round(13.5) %d",
             career_round(sqrtf(6.0f) * 9.0f * 512.0f), career_round(0.15f * 90.0f), career_round(12.5f), career_round(13.5f));
    log(line);
}

/* The season's reward (sub_472320), when its last race is carried: the opponents with fewer points add their strength,
   as many half of it (a tie), more: no title; V = sqrt(races) S x 512 (alone), 256 (tied) or 128, Champ multipliers. */
static void reward_season(const CareerSeason *cs, int races) {
    SeasonCar cars[GAME_SLOTS];
    int ai_of[GAME_SLOTS], n = race_season_cars(cars, ai_of, GAME_SLOTS), e, c, beaten = 0, tie = 0, me = player_car(cars, ai_of, n);
    float P = cs->entry[SEASON_PLAYER].points, S = 0;
    if (me < 0) return;
    for (e = 0; e < SEASON_PLAYER; e++) {
        const SeasonEntry *en = &cs->entry[e];
        float f = 1.0f;
        if (!en->active) continue;
        for (c = 0; c < n; c++) {
            if (ai_of[c] >= 0 && ai_slot(ai_of[c]) - 1 == en->orig_grid) f = car_force(&cars[c], cars[me].power);
        }
        if (en->points > P) beaten = 1;
        else if (en->points == P) {
            S += f * 0.5f;
            if (!beaten) tie = 1;
        } else {
            S += f;
        }
    }
    pay(CAREER_PAY_CHAMP, sqrtf((float)races) * S * (beaten ? 128.0f : tie ? 256.0f : 512.0f));
}

/* A race begins (sub_4711E0, Steward::Restart): TotalRaces, AvgStartPosition, with opponents TotalRacesWithAI and
   AvgOpponentStrength, AvgRaceDistance (100 x Race Length), a pole of modes 3 and 4. */
static void career_race_start(int kind, int grid) {
    Career *c = &g_career;
    int n, k;
    float x;
    if (kind != 7 || !c->path[0]) return;
    n = ++c->total_races;
    if (n == 1) c->avg_start = (float)grid;
    else if (n >= 2) c->avg_start = clampf(((float)(n - 1) * c->avg_start + (float)grid) / (float)n, 1.0f, 104.0f);
    if (settings_value("Opponents", 0) > 0) {
        k = c->total_races_ai;
        c->total_races_ai = k + 1 == 0 ? 1 : k + 1;
        c->avg_opp = clampf(((float)k * c->avg_opp + settings_value("AI Driver Strength", 95.0f)) / (float)(k + 1), 70.0f, 120.0f);
    }
    x = 100.0f * settings_value("Race Length", 0.1f);
    if (n >= 2) c->avg_dist = ((float)(n - 1) * c->avg_dist + x) / (float)n;
    else if (n == 1) c->avg_dist = c->avg_dist + x;
    else c->avg_dist = x / (float)n;
    c->avg_dist = clampf(c->avg_dist, 1.0f, 200.0f);
    if ((g_game_mode == GAME_MODE_GRANDPRIX || g_game_mode == GAME_MODE_CHAMPIONSHIP) && grid == 1) c->total_poles++;
}

/* A race arrives (sub_471260): AvgFinishPosition, TotalWins, TotalPointsScored in modes 3 and 4. */
static void career_race_end(void) {
    SeasonCar cars[GAME_SLOTS];
    int ai_of[GAME_SLOTS], n, me, p, races;
    Career *c = &g_career;
    if (!c->path[0] || race_session_kind() != 7) return;
    n = race_season_cars(cars, ai_of, GAME_SLOTS);
    me = player_car(cars, ai_of, n);
    if (me < 0) return;
    p = cars[me].place;
    races = c->total_races;
    if (races >= 2) c->avg_finish = ((float)(races - 1) * c->avg_finish + (float)p) / (float)races;
    else if (races == 1) c->avg_finish = c->avg_finish + (float)p;
    else c->avg_finish = 104.0f;
    c->avg_finish = clampf(c->avg_finish, 1.0f, 104.0f);
    if (p == 1) c->total_wins++;
    lookups_set();
    if (g_game_mode == GAME_MODE_GRANDPRIX || g_game_mode == GAME_MODE_CHAMPIONSHIP) c->total_points += season_points(cars, n, me, 7, 0);
}

/* A session closes (sub_474690): the track's records and TotalLaps; then the gains of the player's timed laps
   (sub_46EE20: 0.15 x the AIW's lap time each) and the debits of his disqualifications (sub_467D60: 2 % of the credits,
   at least of 5 000). */
static void career_session_close(int kind, int laps, float best) {
    const CatalogItem *trk = content_selected_track(g_cat), *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
    char file[PATH_CAP], name[96], *p;
    int n;
    if (!g_career.path[0] || race_replay_mode_on()) return;
    file[0] = 0;
    name[0] = 0;
    if (trk) {
        /* The track's list keeps its names in capitals, as the vehicles' (TracksDir + the path found, _strupr): the
           player's files have BRIANZA_JR, GAMEDATA\LOCATIONS\BRIANZA\BRIANZA_JR\BRIANZA_JR. */
        career_relative_file(&g_career, trk->path, file, sizeof(file));
        p = strrchr(file, '.');
        if (p) *p = 0;
        str_copy(name, sizeof(name), trk->stem);
        for (p = file; *p; p++) *p = (char)toupper((unsigned char)*p);
        for (p = name; *p; p++) *p = (char)toupper((unsigned char)*p);
    }
    if (owned) refresh_upgrades();
    career_track_session(&g_career, name, file, owned ? upgrades_class(&g_upgrades, owned, car->category) : "", laps, best, kind);
    {
        /* Each timed lap: 0.15 x the AIW's reference lap time of its crossing (+0x1B8, flt_74B658), when positive. */
        float T[32];
        int count[32], g, ng = race_take_timed_laps(T, count, 32);
        for (g = 0; g < ng; g++) {
            char line[160];
            for (n = count[g]; n > 0 && T[g] > 0; n--) career_pay(&g_career, CAREER_PAY_LAP, 0.15f * T[g]);
            snprintf(line, sizeof(line), "career: %d timed laps, reference lap %.3f s -> experience %d, credits %d", count[g], T[g],
                     g_career.experience, g_career.money);
            apps_log(line);
        }
    }
    g_career_gen++;
}

/* Restart Race: the race left is paid when half done (spec_carriere 2.11). */
static void career_restart(void) {
    if (race_session_kind() == 7 && race_mid_session()) reward_race();
}

/* Leaving a weekend outside the championship (DynMan::Post, Steward::Post): the session's gain when half done
   (qualifying or race), the race's arrival, then the files saved. */
static void career_weekend_leave(void) {
    int kind = race_session_kind();
    if (!g_career.path[0] || race_replay_mode_on() || g_game_mode == GAME_MODE_CHAMPIONSHIP) return;
    if (race_mid_session()) {
        if (kind == 5) reward_qual();
        else if (kind == 7) reward_race();
    }
    if (kind == 7) career_race_end();
}

/* The multipliers of the career loaded (sub_4738D0): the lookup with the player file's Season (spec_carriere 1.4). */
static const char *career_key(const char *name) {
    return season_key(name);
}

static void career_load_mults(const char *season_name) {
    const Rfm *rfm = current_rfm();
    season_lookup_set(rfm ? rfm->path : "", apps_track_path(), season_name);
    career_set_mults(&g_career, career_key);
}

/* ---- the championship's weekend (spec_championnat 2 to 5) ---- */

/* The Team of a season entry's VEH (sub_46DA30, +0x78), "" when the VEH is not found. */
static const char *veh_team_cb(const char *veh_file, void *ctx) {
    int i = catalog_of_cch(veh_file);
    (void)ctx;
    return i >= 0 ? content_field(&g_cat->vehicles[i], "Team") : "";
}

/* The visible track (SeasonRaces: the GDBs the rFm's Track Filter takes) of an event's name, without case. */
static int track_of_event(const char *event) {
    int i;
    if (!g_cat || !event || !event[0]) return -1;
    for (i = 0; i < g_cat->visible_track_count; i++) {
        if (strcasecmp(g_cat->tracks[g_cat->visible_tracks[i]].stem, event) == 0) return i;
    }
    return -1;
}

/* Prepare the current race (sub_471120 -> sub_470F30): SceneOrder's line CurrentRace becomes the menu's circuit (an
   event not found: the game's log line, then the first line found), the season's vehicle the player's, every active
   entry its control. Called by NEXT RACE, LOAD CIRCUIT and after a race not the last. 0 when no race is chosen. */
static int season_prepare(void) {
    CareerSeason *cs = career_current_season_rw(&g_career);
    int count, race, found, r, i;
    if (!cs || !g_cat) return 0;
    lookups_set();
    count = season_race_count();
    race = cs->current_race;
    if (race < 0 || race >= count) return 0;
    found = track_of_event(season_race_event(race));
    if (found < 0) {
        char line[200];
        snprintf(line, sizeof(line), "Could not find %s as referenced in RFM/season file", season_race_event(race));
        apps_log(line);
        for (r = 0; r < count && found < 0; r++) found = track_of_event(season_race_event(r));
        if (found < 0) return 0;
    }
    g_cat->track_pick = found;
    g_scroll[LIST_DESC_TRACK] = 0;
    open_track_ancestors();
    plr_scene(content_selected_track(g_cat));
    /* The player drives the season's vehicle (sub_453EB0); the entries their controls (sub_46D930). */
    i = catalog_of_cch(cs->entry[SEASON_PLAYER].veh_file);
    if (i >= 0) content_select_vehicle(g_cat, g_cat->vehicles[i].path);
    cs->entry[SEASON_PLAYER].control = 0;
    for (r = 0; r < SEASON_PLAYER; r++) {
        if (cs->entry[r].active) cs->entry[r].control = 1;
    }
    lookups_set();
    return 1;
}

int apps_champ_first_session(void) {
    const CareerSeason *cs = g_game_mode == GAME_MODE_CHAMPIONSHIP ? career_current_season(&g_career) : 0;
    return cs ? (cs->race_session >= 1 && cs->race_session <= 7 ? cs->race_session : 1) : 0;
}

/* The championship's grid (sub_46D930: grid = CurrentGridPosition + 1): slot 0 the player, 1 + d the entry d. */
int apps_champ_grid(int *grid_of_slot, int cap) {
    const CareerSeason *cs = g_game_mode == GAME_MODE_CHAMPIONSHIP ? career_current_season(&g_career) : 0;
    int a, d;
    if (!cs || cap < 1) return 0;
    a = career_season_opponents(cs);
    grid_of_slot[0] = cs->entry[SEASON_PLAYER].cur_grid;
    for (d = 0; d < a && 1 + d < cap; d++) grid_of_slot[1 + d] = cs->entry[d].cur_grid;
    return 1 + d;
}

/* Starting Pos 105, "Selected Season" (sub_470B20, spec_reglages E.1), for a weekend whose field was just drawn: each
   car's key is the rank (from 1) of its driver's name (the player's name of the PLR, an entry's driver) among the
   children of the Qualifying section of the event's GDB block, without case; 104 when not there or without the section.
   A selection sort with swaps (for each place, the first strictly smaller key after it), then the places 1..N in that
   order: grid_of_slot[slot] = the 0-based place (slot 0 the player, 1 + d the entry d). Returns the cars. The sort: for
   each place, every later car with a strictly smaller key is swapped into it (not stable for equal keys). The list's
   times (the grid times, 10 s or more) are not kept: the port has no grid time. */
int apps_season_grid(int *grid_of_slot, int cap) {
    int n = 1 + (g_field_on ? g_field_n : 0), sec, i, j, c, order[GAME_SLOTS], key[GAME_SLOTS];
    if (n > cap) n = cap;
    if (n > GAME_SLOTS) n = GAME_SLOTS;
    lookups_set();
    sec = season_gdb_section("Qualifying");
    for (i = 0; i < n; i++) {
        const char *name = i == 0 ? (g_player[0] ? g_player : "Player") : g_field_name[i - 1], *child;
        order[i] = i;
        key[i] = 104;
        for (c = 0; sec >= 0 && (child = season_child_name(sec, c))[0]; c++) {
            if (strcasecmp(child, name) == 0) {
                key[i] = c + 1;
                break;
            }
        }
    }
    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n; j++) {
            if (key[order[j]] < key[order[i]]) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    for (i = 0; i < n; i++) grid_of_slot[order[i]] = i;
    return n;
}

/* What the session carries to the season (sub_4596C0 -> sub_472A10): the cars in their slots' order, each entry's car
   (the AI car of slot 1 + d is the entry d). */
static int champ_carry(CareerSeason *cs, int kind) {
    SeasonCar cars[GAME_SLOTS];
    int ai_of[GAME_SLOTS], car_of_entry[SEASON_ENTRIES], n, c, e;
    n = race_season_cars(cars, ai_of, GAME_SLOTS);
    for (e = 0; e < SEASON_ENTRIES; e++) car_of_entry[e] = -1;
    for (c = 0; c < n; c++) {
        if (ai_of[c] < 0) {
            car_of_entry[SEASON_PLAYER] = c;
        } else {
            int d = ai_slot(ai_of[c]) - 1;
            if (d >= 0 && d < SEASON_PLAYER) car_of_entry[d] = c;
        }
    }
    lookups_set();
    if (!season_carry(cs, kind, cars, n, car_of_entry)) return 0;
    /* The last race carried: the season's reward (sub_472A10 -> sub_472320). */
    if (cs->race_session == 7 && cs->current_race + 1 >= season_race_count()) reward_season(cs, season_race_count());
    return 1;
}

static int champ_carry_race(CareerSeason *cs, void *ctx) {
    (void)ctx;
    return champ_carry(cs, 7);
}

/* Next Session in a championship (sub_4BCA80, sub_4647E0): leaving the qualifying with the session's mark carries it
   (pole, grid); then RaceSession goes on by one for each session skipped and one for the move (sub_472E30), from its
   own value (Restart Weekend does not touch it, spec_championnat 13 No. 11). */
static void champ_next_session(int from, int to) {
    CareerSeason *cs = g_game_mode == GAME_MODE_CHAMPIONSHIP ? career_current_season_rw(&g_career) : 0;
    int k, races, mid = from == 5 && to == 6 && race_mid_session();
    /* The qualifying's gain, in every mode (sub_4647E0 -> sub_4596C0), then in a championship the season. */
    if (mid && !race_replay_mode_on()) reward_qual();
    if (!cs) return;
    lookups_set();
    races = season_race_count();
    if (mid) champ_carry(cs, 5);
    for (k = from; k < to; k++) season_advance(cs, races, champ_carry_race, 0);
    g_career_gen++;
}

/* Leaving a session of the championship (sub_4BDA30): in the race, a car still running has the race simulated, the
   race carried (sub_4BCBC0: with the mark, then always by the advance), winRace, the next race (CurrentRace + 1,
   status 3 after the last), the title (TotalChampionships, windrivers), winconstructors, the next track and its video
   (sub_4BCD20, sub_4BD900); then, whatever the session, the player file and the career are saved (sub_45C3B0). */
void apps_champ_leave(void) {
    CareerSeason *cs = career_current_season_rw(&g_career);
    if (!race_active()) return;
    if (!race_replay_mode_on()) {
        /* MetersDriven (DynMan::Post, sub_481980): the weekend's distance of the player's car, held to [0 ; 20 000 000],
           added to the owned vehicle of its VEH (an unsigned sum). */
        const CatalogItem *car = content_selected_vehicle(g_cat);
        OwnedVehicle *ov = car ? career_owned(&g_career, car->path) : 0;
        float d = race_weekend_distance();
        if (ov) {
            unsigned m = (unsigned)ov->meters_driven + (unsigned)career_round(d < 0 ? 0 : d > 20000000.0f ? 20000000.0f : d);
            ov->meters_driven = (int)m;
        }
    }
    if (g_game_mode != GAME_MODE_CHAMPIONSHIP) {
        career_weekend_leave();
        return;
    }
    if (cs && race_session_kind() == 7) {
        SeasonCar cars[GAME_SLOTS];
        int ai_of[GAME_SLOTS], n, c, won = 0, races, ended, drivers_first = 0, constructors_first = 0;
        race_leave_simulate();
        lookups_set();
        races = season_race_count();
        if (race_mid_session()) {
            reward_race();
            champ_carry(cs, 7);
        }
        n = race_season_cars(cars, ai_of, GAME_SLOTS);
        for (c = 0; c < n; c++) {
            if (ai_of[c] < 0) won = cars[c].place == 1;
        }
        {
            /* The test log: each car's place, laps, status and points. */
            char line[1600];
            size_t ln = (size_t)snprintf(line, sizeof(line), "championship race:");
            for (c = 0; c < n && ln < sizeof(line); c++) {
                ln += (size_t)snprintf(line + ln, sizeof(line) - ln, " [%s p%d l%d s%d %.0f]", ai_of[c] < 0 ? "player" : "ai", cars[c].place, cars[c].laps,
                                       cars[c].status, season_points(cars, n, c, 7, 0));
            }
            apps_log(line);
        }
        season_advance(cs, races, champ_carry_race, 0);
        career_race_end();
        ended = cs->status == 3;
        if (ended && cs->entry[SEASON_PLAYER].points_pos == 0) {
            g_career.total_champ++;
            drivers_first = 1;
        }
        if (ended) {
            const char *mine = veh_team_cb(cs->entry[SEASON_PLAYER].veh_file, 0);
            constructors_first = season_constructor_position(cs, mine, veh_team_cb, 0) == 1;
        }
        movie_championship_race(won, ended, drivers_first, constructors_first);
        if (!ended && season_prepare()) movie_championship_track(apps_track_path());
    }
    if (g_player[0]) profile_save();
    if (g_career.path[0]) career_save(&g_career);
    g_career_gen++;
}

/* The drivers' standings of CAREER_PAGE_ONE and CAREER NEXT RACE STANDINGS (59 and 68, sub_4E6A60(1)), made when the
   page opens (method +0x5C, spec_championnat 13 No. 1). */
static char (*g_stand_rows)[200];
static int g_stand_n;

static void standings_make(void) {
    const CareerSeason *cs = career_current_season(&g_career);
    g_stand_n = 0;
    if (!cs) return;
    g_stand_rows = xrealloc(g_stand_rows, (size_t)SEASON_ENTRIES * sizeof(*g_stand_rows));
    g_stand_n = season_standings(cs, veh_team_cb, 0, g_stand_rows, SEASON_ENTRIES);
}

/* CAREER_PAGE_ONE's season status (sub_4C8EB0). */
static void season_status_text(char *out, size_t cap) {
    lookups_set();
    season_status(career_current_season(&g_career), out, cap);
}

void apps_draw(const Gizmo *g, int w, int h, int hover) {
    ListKind kind = list_kind(g->kind);
    const char *k = g->kind;
    const CatalogItem *car = content_selected_vehicle(g_cat);
    char text[128];
    int align = g->align == 'c' || g->align == 'r' || g->align == 'l' ? g->align : 'l';
    if (kind != LIST_NONE) {
        if (kind == LIST_UPGRADES) {
            /* The page coming back shows the car with its installed levels again (sub_4E86D0). */
            if (g_up_preview == 0) up_prev_sync(car, 1);
            g_up_preview = 2;
        }
        draw_list(kind, g, w, h, hover);
        return;
    }
    if (strncmp(k, "APP_PICTURE_", 12) == 0 && (str_eq(k + 12, "GAMEICONDISPLAY") || str_eq(k + 12, "GAMEEXAMPLEDISPLAY") ||
                                                str_eq(k + 12, "TEAMPARENTDIRECTORYDEPENDENT") || str_eq(k + 12, "TEAMTHEMEDDISPLAY") ||
                                                str_eq(k + 12, "FLAGICONDISPLAY"))) {
        const char *file = picture_file(g);
        if (file[0]) ui_picture_file_own(file, g->x, g->y, w, h);
        else if (str_eq(k + 12, "GAMEICONDISPLAY") || str_eq(k + 12, "GAMEEXAMPLEDISPLAY")) ui_surface("DFCarIcon.bmp", g->x, g->y, w, h);
        return;
    }
    if (str_eq(k, "APP_PICTURE_TEAMTHEMEMAINBACKGROUND")) {
        /* The team's background (class 265, sub_4EEC30; its loader sub_4D1500, entry +0xA0): <VEH folder>\
           <Manufacturer>MainBK.jpg, else DFMainBk.jpg of the menus' pictures, at its own size (sub_506E90). The class
           draws only that picture, never its AttributeSet's: with neither file it fills its rectangle with 0x00010101
           (alpha 0), which shows nothing. Real game, 21 November 2026: no car outline (static_car_side, carside0000.tga)
           over the profile page's statistics. */
        const char *file = picture_file(g);
        int pw, ph;
        if (file[0]) ui_picture_file_own(file, g->x, g->y, w, h);
        else if (ui_surface_size("DFMainBk.jpg", &pw, &ph)) ui_surface("DFMainBk.jpg", g->x, g->y, pw, ph);
        return;
    }
    if (str_eq(k, "APP_ANIMATION_CREDITS")) {
        credits_draw(g, attr_of(g), w, h);
        return;
    }
    if (strcasecmp(k, "GENERIC_TEXT_BOX") == 0) {
        draw_text_box_widget(g);
        return;
    }
    if (str_eq(k, "APP_SELBOX_HELMETDESCRIPTION")) {
        /* vehtemp.ini: the content is not established (M); the box only. */
        draw_frame_basic(g, 0);
        return;
    }
    if (str_eq(k, "APP_TEXTVALUE_GAMEVERSION")) {
        /* The executable's version (the OSC's "1.185" is an example text, M on the form). */
        draw_value(g, w, h, "1.255", align);
        return;
    }
    if (is_spinner(k)) {
        draw_spinner(g, w, h, hover >= 0);
        if (garage_is_spinner(k)) gear_bar_draw(g);
        return;
    }
    if (is_slider(k)) {
        draw_slider(g, w, h, hover >= 0);
        return;
    }
    if (is_check(k)) {
        draw_check(g, w, h, hover >= 0);
        return;
    }
    if (str_eq(k, "APP_PICTURE_TRACKDEPENDENT")) {
        draw_track_picture(g, w, h);
        return;
    }
    draw_frame_basic(g, hover >= 0);
    if (str_eq(k, "APP_TOGGLEAUTOSCROLLCHATBOX") || str_eq(k, "APP_TOGGLERELEVANTSETUPS") || str_eq(k, "APP_TOGGLESHOWONLYOWNED")) {
        /* The toggles (their common method sub_4FD9D0, entry +0xA4 of four classes): Caption2 while the bound value is
           on, Caption3 while it is off, through the dictionary when drawn (the real game in French shows "Achetées" and
           "(toutes les équipes)" for the Caption3 "Show Owned" and "(All Teams Displayed)", which the OSC's reading does
           not translate; 21 November 2026 capture), centred on the widget's rectangle in both directions, even the
           4 x 4 one of "(All Teams Displayed)". Bound values: the chat box's Autoscroll (dword_74FC68, sub_4E1F50),
           Relevant Setups Only, the owned teams only (dword_AB917C, sub_4CCEE0). */
        int on = str_eq(k, "APP_TOGGLEAUTOSCROLLCHATBOX") ? g_chat_auto
                 : str_eq(k, "APP_TOGGLERELEVANTSETUPS") ? garage_relevant_only()
                                                          : g_cat->only_owned;
        draw_caption(g, w, h, hover >= 0, lang_tr(on ? g->caption2 : (g->caption3[0] ? g->caption3 : g->caption)), 'b');
    } else if (str_eq(k, "APP_TEXTVALUE_CAREERCREDITS")) {
        money_text(g_career.money, text, sizeof(text));
        draw_value(g, w, h, text, align);
    } else if (str_eq(k, "APP_TEXTVALUE_MP_ENUM_STATUS") || str_eq(k, "APP_TEXTVALUE_MP_JOIN_FAILURE_MESSAGE") ||
               strncmp(k, "APP_TEXTVALUES_MPINFO_", 22) == 0) {
        /* The multiplayer's texts (spec_multijoueur 3.2, 3.5): the list's status, the join's failure, the server picked. */
        NetServerInfo si;
        static const char *const sessions[8] = {"Test Day", "Practice 1", "Practice 2", "Practice 3", "Practice 4", "Qualifying", "Warmup", "Race"};
        int have = g_mp_pick >= 0 && net_list_entry(g_mp_pick, &si, 0, 0, 0);
        text[0] = 0;
        if (str_eq(k, "APP_TEXTVALUE_MP_ENUM_STATUS")) {
            int st = net_join_state(text, sizeof(text));
            /* the update under way: "Searching..."; over without any: "No Games Available" (sub_4DDBE0's texts) */
            if (st == NET_JOIN_TRYING) snprintf(text, sizeof(text), "%s", lang_tr("Joining..."));
            else if (st != NET_JOIN_FAILED && net_list_busy() && !net_list_count()) snprintf(text, sizeof(text), "%s", lang_tr("Searching..."));
            else if (st != NET_JOIN_FAILED && !net_list_count()) snprintf(text, sizeof(text), "%s", lang_tr("No Games Available"));
            else if (st != NET_JOIN_FAILED) snprintf(text, sizeof(text), "%d %s", net_list_count(), lang_tr("servers"));
        } else if (str_eq(k, "APP_TEXTVALUE_MP_JOIN_FAILURE_MESSAGE")) {
            /* the game's refusals through its dictionary, the port's through its own (porttext.h) */
            net_join_state(text, sizeof(text));
            {
                const char *t = port_ui_tr(text);
                if (t != text) str_copy(text, sizeof(text), t);
            }
        } else if (have && str_eq(k, "APP_TEXTVALUES_MPINFO_DAMAGEMUL")) {
            snprintf(text, sizeof(text), "%d%%", si.damage);
        } else if (have && str_eq(k, "APP_TEXTVALUES_MPINFO_FLAGRULES")) {
            snprintf(text, sizeof(text), "%d", si.flag_rules);
        } else if (have && str_eq(k, "APP_TEXTVALUES_MPINFO_TIME")) {
            snprintf(text, sizeof(text), "%u:%02u", si.time_left_ms / 60000u, si.time_left_ms / 1000u % 60u);
        } else if (have && str_eq(k, "APP_TEXTVALUES_MPINFO_LAPS")) {
            snprintf(text, sizeof(text), "%u", si.laps_left);
        } else if (have && str_eq(k, "APP_TEXTVALUES_MPINFO_SESSION")) {
            str_copy(text, sizeof(text), lang_tr(sessions[si.session & 7]));
        } else if (have && str_eq(k, "APP_TEXTVALUES_MPINFO_MODNAME")) {
            str_copy(text, sizeof(text), si.rfm);
        }
        draw_value(g, w, h, text, align);
    } else if (str_eq(k, "APP_TEXTVALUE_CARCLASS")) {
        /* sub_4C9310: the class of the owned vehicle as its installed upgrades make it, "Vehicle not owned" otherwise. */
        if (car) {
            const OwnedVehicle *owned = career_owned(&g_career, car->path);
            if (owned) {
                refresh_upgrades();
                snprintf(text, sizeof(text), "%s%s", lang_tr("Class as configured: "), upgrades_class(&g_upgrades, owned, car->category));
            } else {
                str_copy(text, sizeof(text), lang_tr("Vehicle not owned"));
            }
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_TEXTVALUE_CURRENTTRACK")) {
        const CatalogItem *track = content_selected_track(g_cat);
        if (track) {
            str_copy(text, sizeof(text), track->label);
            /* In capitals under the dictionary's locale, then through the dictionary (sub_4C9430). */
            lang_upper(text);
            draw_value(g, w, h, lang_tr(text), align);
        }
    } else if (str_eq(k, "APP_TEXTVALUE_PROFILENAME")) {
        /* Its first drawing (+0xA0, sub_4E05E0) sets Display Driver Stats back to 0, whatever the player file says: the
           menus' object is made once a run. */
        static int first = 1;
        if (first) {
            first = 0;
            settings_store("Display Driver Stats", 0.0f);
        }
        draw_value(g, w, h, g_player, align);
    } else if (str_eq(k, "APP_TEXTVALUE_REPLAYCURRENTDRIVER")) {
        /* The car the camera follows (REPLAYCHANGEVEHICLE): "(P) Name" with its place in the session (sub_4E06B0,
           spec_pages_osc 5 T2), the name alone without a place. */
        char name[48], team[32], cls[16];
        int ai = race_watched_ai(), place = 0, r, n;
        RaceStanding st[race_field_n()];
        if (replay_driver(ai, name, sizeof(name))) {
        } else if (ai >= 0) ai_driver(ai, name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        else apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        n = race_active() && !race_replay_mode_on() ? race_standings(st, race_field_n()) : 0;
        for (r = 0; r < n && !place; r++) {
            if (st[r].ai == ai) place = r + 1;
        }
        /* In a file, the place of the recorded standings (class 3, 5). */
        if (race_replay_mode_on()) place = replay_place(race_replay_slot());
        if (place > 0) snprintf(text, sizeof(text), "(%d) %s", place, name);
        else str_copy(text, sizeof(text), name);
        draw_value(g, w, h, text, align);
    } else if (str_eq(k, "APP_TEXTVALUE_INSTANTREPLAYSTATUS")) {
        /* The monitor (sub_4C96A0): "*LIVE*", or during an instant replay "Tape Delay: n s", n its delay behind the
           session rounded, each word through the dictionary. */
        if (race_active()) {
            int d = race_instant_active() ? race_tape_delay() : 0;
            if (d) snprintf(text, sizeof(text), "%s %d %s", lang_tr("Tape Delay:"), d, lang_tr("s"));
            else str_copy(text, sizeof(text), lang_tr("*LIVE*"));
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_TEXT_RF_REPLAYTIME")) {
        if (replay_file_active()) {
            double a, b;
            int t;
            replay_range(&a, &b);
            t = (int)(replay_time() - a);
            if (t < 0) t = 0;
            snprintf(text, sizeof(text), "%s%2d:%02d", lang_tr("Current Time: "), t / 60, t % 60);
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_TEXTVALUE_REPLAYSPEED") || str_eq(k, "APP_TEXTVALUE_REPLAYRPM") || str_eq(k, "APP_TEXTVALUE_REPLAYGEAR")) {
        float speed, rpm;
        int gear;
        if (race_replay_car(0, 0, &speed, &rpm, &gear)) {
            /* The game's texts (sub_4E06B0, spec_pages_osc 5 T2): the speed truncated, "%d kph" with Speed Units KPH,
               else "%d mph" (x 2.236936); "%d RPM"; "Gear: %c" (R, N, 1..9). The unit, "RPM" and "Gear:" through the
               dictionary, each on its own ("%d %s", "%s %c"). */
            /* Rounded to the nearest (the FPU's fistp, sub_481B70), not truncated. */
            if (k[20] == 'S') {
                if (settings_value("Speed Units", 1) > 0.5f) snprintf(text, sizeof(text), "%d %s", (int)lrint(fabs((double)speed) * 3.6), lang_tr("kph"));
                else snprintf(text, sizeof(text), "%d %s", (int)lrint(fabs((double)speed) * 2.236936292054402), lang_tr("mph"));
            } else if (k[20] == 'R') {
                snprintf(text, sizeof(text), "%d %s", (int)lrint((double)rpm), lang_tr("RPM"));
            } else if (gear >= 10) {
                /* A gear past the ninth (the engine's extension, manual "More than seven forward gears (an extension of
                   the engine)"): its number in full. */
                snprintf(text, sizeof(text), "%s %d", lang_tr("Gear:"), gear);
            } else {
                snprintf(text, sizeof(text), "%s %c", lang_tr("Gear:"), gear < 0 ? 'R' : gear == 0 ? 'N' : (char)('0' + gear));
            }
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_TEXTVALUE_REPLAYLAPNUMBER") || str_eq(k, "APP_TEXTVALUE_REPLAYLAPTIME") ||
               str_eq(k, "APP_TEXTVALUE_REPLAYSECTORNUMBER") || str_eq(k, "APP_TEXTVALUE_REPLAYSECTORTIME")) {
        /* The followed car's timing at the replay time (sub_4E06B0 with sub_44A730, from the timing lines of the file):
           "Sector n" (the line driven to; the lap's line shows 3), "Lap n", "Sector N/A" / "Lap N/A" without one;
           the times "m:ss / m:ss.mmm" (into it / its time), nothing when one is unknown. */
        int slot = race_replay_slot(), sector, lap;
        float sec_t, sec_ref, lap_t, lap_ref;
        if (slot >= 0) {
            replay_lap_info(slot, &sector, &lap, &sec_t, &sec_ref, &lap_t, &lap_ref);
            text[0] = 0;
            if (str_eq(k, "APP_TEXTVALUE_REPLAYSECTORNUMBER")) {
                if (sector < 0) snprintf(text, sizeof(text), "%s %s", lang_tr("Sector"), lang_tr("N/A"));
                else snprintf(text, sizeof(text), "%s %d", lang_tr("Sector"), sector == 0 ? 3 : sector);
            } else if (str_eq(k, "APP_TEXTVALUE_REPLAYLAPNUMBER")) {
                if (lap < 0) snprintf(text, sizeof(text), "%s %s", lang_tr("Lap"), lang_tr("N/A"));
                else snprintf(text, sizeof(text), "%s %d", lang_tr("Lap"), lap);
            } else {
                int sec = str_eq(k, "APP_TEXTVALUE_REPLAYSECTORTIME");
                float a = sec ? sec_t : lap_t, b = sec ? sec_ref : lap_ref;
                if (a >= 0 && b >= 0)
                    snprintf(text, sizeof(text), "%d:%02d / %d:%02d.%03d", (int)(a * 0.016666668f), (int)fmod(a, 60.0), (int)(b * 0.016666668f),
                             (int)fmod(b, 60.0), (int)(fmod(b, 1.0) * 1000.0));
            }
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_TEXTVALUE_REPLAYUPGRADECODE")) {
        /* The followed car's upgrade code (sub_4E06B0): its eight bytes in hex, the file's entry of its slot. */
        unsigned char code[8];
        if (replay_upgrade_code(race_replay_slot(), code)) {
            snprintf(text, sizeof(text), "%02x%02x%02x%02x %02x%02x%02x%02x", code[0], code[1], code[2], code[3], code[4], code[5], code[6], code[7]);
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_BUTTON_RF_TIMELINE")) {
        studio_draw_timeline(g, w, h);
    } else if (str_eq(k, "APP_BUTTON_RF_TIMELINE_POINTER")) {
        studio_draw_pointer(g, w, h);
    } else if (str_eq(k, "APP_TEXTVALUE_CURRENTSESSION")) {
        if (race_active()) {
            char *c;
            /* The session's name in capitals through the dictionary, then a private qualifying's " (PRIVATE)", each
               part translated (sub_4C94A0). */
            str_copy(text, sizeof(text), race_session_name());
            for (c = text; *c; c++) *c = (char)toupper((unsigned char)*c);
            str_copy(text, sizeof(text), lang_tr(text));
            if (race_session_private()) snprintf(text + strlen(text), sizeof(text) - strlen(text), " %s", lang_tr("(PRIVATE)"));
            draw_value(g, w, h, text, align);
        }
    } else if (str_eq(k, "APP_TEXTVALUE_GRIDHEADINGTEAM")) {
        /* "SECTORS" while the list shows a driver's laps (sub_4CA710). */
        draw_value(g, w, h, g_lap_slot >= 0 ? lang_tr("SECTORS") : g->caption, align);
    } else if (str_eq(k, "APP_TEXTVALUE_CURRENTSESSIONTIME")) {
        if (race_active()) {
            race_session_clock(text, sizeof(text));
            draw_value(g, w, h, text, align);
        }
    } else if (strncmp(k, "APP_TEXTVALUE_WEATHER", 21) == 0 && race_active() &&
               wfx_monitor_text(k, settings_value("Measurement Units", 0) > 0.5f, text, sizeof(text))) {
        /* The monitor's conditions (spec_meteo 7.3). */
        draw_value(g, w, h, text, align);
    } else if (str_eq(k, "APP_TEXTVALUE_CONTROLCONFIGQUERY") || str_eq(k, "APP_TEXTVALUE_CONTROLCONFIGQUERYTWO")) {
        /* POPUP_CONTROL_SET: the command waiting for its input, then the reserved key or the command already using it. */
        controls_query_text(str_eq(k, "APP_TEXTVALUE_CONTROLCONFIGQUERYTWO"), text, sizeof(text));
        draw_value(g, w, h, text, align);
    } else if (str_eq(k, "APP_TEXTVALUE_SEASONSTATUS")) {
        season_status_text(text, sizeof(text));
        if (text[0]) draw_value(g, w, h, text, align);
    } else if (str_eq(k, "APP_TEXTVALUE_GAMEMESSAGE")) {
        if (g_msg[0]) {
            const Attribute *a = attr_of(g);
            if (a && a->frame_count > 1) {
                ui_attr_frame(a, 1, g->x, g->y);
            }
            ui_text_box(ui_attr_font(a, 0), g->x + 8, g->y, 780, h > 0 ? h : 25, 'l', 0, port_ui_tr(g_msg));
        }
    } else if (garage_text(k, text, sizeof(text))) {
        if (strchr(text, '\n')) {
            /* A list of lines (the vertical tyre temperatures, sub_508C20): one under the other at the font's height. */
            Gizmo line = *g;
            float lh = ui_font_height(ui_attr_font(attr_of(g), 0));
            char *s = text, *e;
            for (;;) {
                e = strchr(s, '\n');
                if (e) *e = 0;
                draw_value(&line, w, (int)lh, s, align);
                if (!e) break;
                line.y += (int)lh;
                s = e + 1;
            }
        } else {
            draw_value(g, w, h, text, align);
        }
    } else if (strncmp(k, "APP_TEXTVALUE_GARAGE", 20) == 0) {
        draw_value(g, w, h, g->caption, align);
    } else if (str_eq(k, "APP_PICTURE_GEARRATIOS")) {
        /* Over the frame (sub_506E90): the chart between the attribute's first two Offset_Pairs, cut at the frame's
           right edge (its picture's width, else the widget's); without two pairs, the frame only (sub_4DE920,
           sub_4FD1A0: the widget's own pairs first, which the port does not keep: none in UI.OSC). */
        const Attribute *a = attr_of(g);
        if (a && a->offset_count >= 2) {
            int fw = a->frame_count > 0 && a->frames[0].w > 0 ? a->frames[0].w : w;
            garage_draw_gears(g->x + a->offsets[0][0], g->y + a->offsets[0][1], g->x + a->offsets[1][0], g->y + a->offsets[1][1],
                              g->x + fw);
        }
    } else if (strncmp(k, "APP_PICTURE_TEST", 16) == 0) {
        draw_input_test(g, k + 16);
    } else if (strncmp(k, "APP_BUTTON_", 11) == 0) {
        draw_caption(g, w, h, hover >= 0, g->caption, 'b');
    }
}

/* ---- input ---- */

static void upgrade_action(int action) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const VehicleDeal *deal = deal_for(car);
    if (!deal || g_up_level < 0) {
        return;
    }
    if (g_up_type == UP_PKG) {
        career_package_action(&g_career, deal, &g_upgrades, action, g_up_level);
        return;
    }
    if (g_up_type < 0) return;
    if (action == 0) {
        career_buy_upgrade(&g_career, deal, &g_upgrades, g_up_type, g_up_level, g_msg, sizeof(g_msg));
    } else if (action == 1) {
        career_sell_upgrade(&g_career, deal, &g_upgrades, g_up_type, g_up_level, g_msg, sizeof(g_msg));
    } else {
        career_install_upgrade(&g_career, deal, &g_upgrades, g_up_type, g_up_level, g_msg, sizeof(g_msg));
    }
}

static int session_button(const char *kind);

int apps_click(const Gizmo *g, int w, int h, int x, int y) {
    ListKind kind = list_kind(g->kind);
    const char *k = g->kind;
    const CatalogItem *car = content_selected_vehicle(g_cat);
    if (kind != LIST_NONE) {
        return list_click(kind, g, w, h, x, y);
    }
    if (is_spinner(k)) {
        return spinner_click(g, w, h, x, y);
    }
    if (is_slider(k)) {
        /* The finger: a press (sub_502120) then at once its release, the garage's slider giving its value (the touch
           has no release of its own; a drag follows with apps_drag). */
        int r = slider_press(g, x, y);
        if (garage_is_slider(k)) slider_release(g);
        return r;
    }
    if (is_check(k)) {
        if (!check_locked(k)) {
            settings_step(settings_find(k), 1);
        }
        return 1;
    }
    if (strncmp(k, "APP_PICTURE_", 12) == 0 || str_eq(k, "APP_ANIMATION_CREDITS") || str_eq(k, "APP_SELBOX_HELMETDESCRIPTION")) {
        return 0;
    }
    if (str_eq(k, "APP_BUTTON_RF_TIMELINE") || str_eq(k, "APP_BUTTON_RF_TIMELINE_POINTER")) {
        /* The release on the timeline places the time (sub_50B2D0, sub_50B5A0). */
        if (replay_file_active()) studio_place(g, w, x);
        return 1;
    }
    press(g, 2);
    if (str_eq(k, "APP_BUTTON_CAREER_BUYVEHICLE")) {
        if (deal_for(car)) {
            career_buy_vehicle(&g_career, deal_for(car), g_msg, sizeof(g_msg));
            g_career_gen++;
        }
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_CAREER_SELLVEHICLE")) {
        const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
        /* A vehicle raced in a season not abandoned: the warning page, the sale waits for its OK (sub_4CEF70). */
        if (owned && career_seasons_using(&g_career, owned->file) > 0) {
            nav_open("CAREER_VEHICLE_IN_ACTIVE_SEASON");
            return -1;
        }
        if (deal_for(car)) {
            refresh_upgrades();
            career_sell_vehicle(&g_career, deal_for(car), &g_upgrades, g_msg, sizeof(g_msg));
            g_career_gen++;
            if (g_cat->only_owned) {
                refilter();
            }
        }
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_CAREER_BUYUPGRADE")) {
        upgrade_action(0);
        g_career_gen++;
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_CAREER_SELLUPGRADE")) {
        upgrade_action(1);
        g_career_gen++;
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_CAREER_INSTALLUPGRADE")) {
        upgrade_action(2);
        g_career_gen++;
        return 1;
    }
    if (str_eq(k, "APP_TOGGLESHOWONLYOWNED")) {
        g_cat->only_owned = !g_cat->only_owned;
        refilter();
        return 1;
    }
    if (str_eq(k, "APP_TOGGLEAUTOSCROLLCHATBOX")) {
        g_chat_auto = !g_chat_auto;
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_FULLSCREENBINK")) {
        /* The button of a full-screen video (sub_4C1990, spec_pc_video 9.15): MovieDir + its Caption1, played over the
           interface whatever Play Movies; nothing when the file is not there. No installed page has one. */
        if (g->caption[0]) movie_play_dir(g->caption, 0);
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_CIRCUITSELECT")) {
        /* LOAD CIRCUIT (sub_4E3B50): a vehicle the player may not drive is refused; a championship loads its season's
           current race; otherwise the possible opponents are listed first, none opening NO_OPPONENTS. */
        if (!car) {
            str_copy(g_msg, sizeof(g_msg), "No vehicle selected");
            return 1;
        }
        if (!vehicle_allowed(car)) {
            str_copy(g_msg, sizeof(g_msg), lang_tr("You are not allowed to drive the current vehicle"));
            return 1;
        }
        /* In game mode 5 (CREATE, spec_multijoueur 3.4) the circuit chosen leads to the rules page, whose LOAD CIRCUIT
           loads it and opens the server (mp_button). */
        if (g_game_mode == GAME_MODE_MULTIPLAYER) {
            if (!content_selected_track(g_cat)) {
                str_copy(g_msg, sizeof(g_msg), "No circuit selected");
                return 1;
            }
            nav_open("MPRULESSETTINGS");
            return -1;
        }
        /* With a G27, the game's devices made again first (sub_4E3B50). */
        ffb_start_button();
        if (g_game_mode == GAME_MODE_CHAMPIONSHIP) {
            season_prepare();
        } else {
            pool_fill();
            if (g_pool_count == 0) {
                nav_open("NO_OPPONENTS");
                return -1;
            }
        }
        if (content_selected_track(g_cat)) {
            plr_scene(content_selected_track(g_cat));
            g_request = APPS_REQ_LOAD_TRACK;
        } else {
            str_copy(g_msg, sizeof(g_msg), "No circuit selected");
        }
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_TOREALTIME")) {
        apps_test_drive();
        return 1;
    }
    if (str_eq(k, "APP_TOGGLERELEVANTSETUPS")) {
        int on = !garage_relevant_only();
        garage_set_relevant_only(on);
        settings_put("Relevant Setups Only", (float)on);
        g_refill[LIST_SETUP_FILES] = 1;
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_NEXTSESSION")) {
        if (!race_next_session()) str_copy(g_msg, sizeof(g_msg), "No more sessions");
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_FINISHSESSION")) {
        race_finish_session();
        return 1;
    }
    if (str_eq(k, "APP_BUTTON_LOADCONTROLLER")) {
        /* Load (sub_4C31D0), a button without OSC actions: the preset chosen is read over the profile's controller file.
           A file not found loads nothing and says nothing, as in the game (the log says why: controls.c). */
        controls_preset_load();
        return 1;
    }
    /* The session's buttons (no OSC actions: pressed as the page's own). */
    if (session_button(k)) return 1;
    if (garage_click(k)) {
        /* Load, Assign, Defaults ("Factory Defaults Loaded" in the message line). */
        const char *m = garage_take_message();
        if (m[0]) str_copy(g_msg, sizeof(g_msg), m);
        g_refill[LIST_SETUP_FILES] = 1;
        return 1;
    }
    return 0;
}

/* Championship buttons, before their page action (spec_reglages E.3). CREATE SEASON (championship options page) makes
   the selected rFm season the current one, running, with the championship options and the chosen vehicle, debits
   the season's EntryFee and saves the career file. Resume picks the running season of that name. */
/* RENAME REPLAY's Accept (sub_4D0240, spec_menus_seance_options 5.3): the picked file takes the typed name. A name
   already used asks first (REPLAY OVERWRITE CONFIRM, -1: the dialog stays under the question); the question's Yes is
   the same button, which then deletes the other file. Rename clears the flag. */
static int g_rp_overwrite;

static int replay_rename(void) {
    char dir[PATH_CAP], from[PATH_CAP], to[PATH_CAP], name[TEXTINPUT_LEN + 8];
    const char *typed = textinput_text("TEXTINPUT_RENAMEREPLAY");
    PlatStat st;
    int i;
    replay_picked();
    if (g_rp_count <= 0 || !typed[0]) return 0;
    replay_dir(g_root, dir, sizeof(dir));
    snprintf(from, sizeof(from), "%s%s", dir, replay_file_name(g_rp_pick));
    snprintf(name, sizeof(name), "%s.Vcr", typed);
    snprintf(to, sizeof(to), "%s%s", dir, name);
    if (strcasecmp(from, to) == 0) return 0;
    if (plat_stat(to, &st) >= 0) {
        if (!g_rp_overwrite) {
            g_rp_overwrite = 1;
            nav_open("REPLAY OVERWRITE CONFIRM");
            return -1;
        }
        plat_remove(to);
    }
    plat_rename(from, to);
    replay_files_refresh();
    for (i = 0; i < g_rp_count; i++) {
        if (strcasecmp(replay_file_name(i), name) == 0) g_rp_pick = i;
    }
    g_rp_info_ok = -1;
    return 1;
}

/* Replay buttons (spec_replay 6.3): the studio's APP_BUTTON_RF_* (sub_50A990) on the playback, the older
   APP_BUTTON_REPLAY* (sub_4C2F30), PLAY REPLAY, Delete and Rename of the replay page. 1 when the button was one of
   them, -1 when its OSC actions are to be skipped. */
static int replay_button(const char *kind) {
    static const struct { const char *kind; int cmd; } speeds[] = {
        {"APP_BUTTON_RF_PLAY", REPLAY_PLAY}, {"APP_BUTTON_RF_PLAYBACKWARD", REPLAY_REWIND}, {"APP_BUTTON_RF_PAUSE", REPLAY_PAUSE},
        {"APP_BUTTON_RF_FF", REPLAY_FAST_FORWARD}, {"APP_BUTTON_RF_RR", REPLAY_FAST_REWIND}, {"APP_BUTTON_RF_SLOWFWD", REPLAY_SLOW},
        {"APP_BUTTON_RF_SLOWBACK", REPLAY_SLOW_REWIND}, {"APP_BUTTON_REPLAYSTOP", REPLAY_PAUSE},
        {"APP_BUTTON_REPLAYREWIND", REPLAY_FAST_REWIND}, {"APP_BUTTON_REPLAYPLAY", REPLAY_PLAY},
        {"APP_BUTTON_REPLAYFASTFORWARD", REPLAY_FAST_FORWARD},
    };
    size_t i;
    if (str_eq(kind, "APP_BUTTON_PLAYREPLAY")) {
        if (replay_picked()) g_request = APPS_REQ_PLAY_REPLAY;
        else str_copy(g_msg, sizeof(g_msg), g_rp_count > 0 ? "Not a replay file of this version" : "No replay file");
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_DELETEREPLAY")) {
        /* Accept of DELETE REPLAY (sub_4CF660): the picked file is removed and the list read again; when it cannot be
           removed the dialog stays (-1). */
        PlatStat st;
        replay_picked();
        if (g_rp_count <= 0 || plat_stat(g_rp_path, &st) < 0 || plat_remove(g_rp_path) < 0) return -1;
        replay_files_refresh();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_REPLAYCHANGEVEHICLE")) {
        /* The next car; in a file's studio its camera becomes the current clip's (sub_4C2F30 case 194). */
        race_watch_next();
        race_studio_camera_to_clip();
        return 1;
    }
    if (replay_file_active()) {
        int r = studio_button(kind);
        if (r) return r;
    }
    if (str_eq(kind, "APP_BUTTON_REPLAYRENAMESELECT")) {
        g_rp_overwrite = 0;
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_REPLAYRENAMECONFIRM")) return replay_rename();
    for (i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
        if (str_eq(kind, speeds[i].kind)) {
            replay_command(speeds[i].cmd);
            return 1;
        }
    }
    if (str_eq(kind, "APP_BUTTON_RF_TOSTART") || str_eq(kind, "APP_BUTTON_REPLAYTOBEGINNING") ||
        str_eq(kind, "APP_BUTTON_RF_TOEND") || str_eq(kind, "APP_BUTTON_REPLAYTOEND")) {
        /* Studio: pause and jump to an end; the older buttons only pause. */
        double a, b;
        replay_range(&a, &b);
        if (strstr(kind, "_RF_")) replay_seek(strstr(kind, "START") ? a : b);
        else replay_command(REPLAY_PAUSE);
        return 1;
    }
    return 0;
}

/* Profile buttons (spec_menus_avant_piste 3.2, 3.3): Accept of PROFILE ADD and FIRST_PROFILE_PAGE creates the profile
   typed (sub_4EB2B0), Accept of R_FACTOR_DELETE_PROFILE deletes the current one (M). 1 when the button was one of
   them, -1 when its OSC actions are to be skipped. */
static int profile_button(const char *kind) {
    if (str_eq(kind, "APP_UNIQUE_BUTTON_ADDPROFILE") || str_eq(kind, "APP_BUTTON_ADDPROFILE")) {
        const Rfm *rfm = current_rfm();
        char name[TEXTINPUT_LEN], helmet[128], nat[128];
        int first = !g_player[0], r;
        str_copy(name, sizeof(name), textinput_text("TEXTINPUT_NEWPROFILENAME"));
        if (!name[0]) return -1;
        str_copy(helmet, sizeof(helmet), settings_string("Helmet", ""));
        str_copy(nat, sizeof(nat), settings_string("Nationality", ""));
        /* The career in use is saved before the player changes (spec_reglages E.3). */
        if (g_career.path[0]) career_save(&g_career);
        r = profile_create(g_root, name, textinput_text("TEXTINPUT_BIRTHDATE"), textinput_text("TEXTINPUT_LOCATION"), rfm ? rfm->file : "");
        if (r == PROFILE_EXISTS) {
            /* sub_4D0B20: the name is taken (compared without case). */
            str_copy(g_msg, sizeof(g_msg), lang_tr("Profile already exists"));
            nav_open("PROFILE EXISTS PAGE");
            return -1;
        }
        if (r != PROFILE_CREATED) {
            str_copy(g_msg, sizeof(g_msg), "Profile could not be created");
            return -1;
        }
        /* Its controller file: Basic Controls from the controllers plugged in, a G25's or a G27's own (sub_45C600). */
        {
            char line[200];
            if (controls_new_profile(g_root, name, line, sizeof(line))) glview_log(line);
        }
        load_profile(name);
        /* The presets written again for the new profile, DISPLAY made Ultra unless Custom (sub_459800). */
        settings_new_profile_presets(display_keys()->obj_detail, display_keys()->tex_detail);
        if (first) {
            /* The first start's spinners chose them before the profile existed. */
            if (helmet[0]) settings_set_string("Helmet", helmet);
            if (nat[0]) settings_set_string("Nationality", nat);
        }
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_DELETEPROFILE")) {
        char name[64];
        str_copy(name, sizeof(name), g_player);
        if (!name[0]) return 1;
        /* Its files go: nothing of it is saved again. */
        career_close(&g_career);
        memset(&g_career, 0, sizeof(g_career));
        profile_delete(g_root, name);
        if (profile_count() > 0) {
            load_profile(profile_name(0));
            return 1;
        }
        load_profile("");
        if (nav_open("FIRST_PROFILE_PAGE")) nav_root();
        return -1;
    }
    return 0;
}

/* ---- the multiplayer's pages (spec_multijoueur 3.2-3.5; net.h) ---- */

/* The server list's row picked; LOAD CIRCUIT of the rules page (the server opens once its track is loaded, main.c);
   LOAD GAME (the join's answer awaited, main.c). */

int apps_mp_take_host(void) {
    int v = g_mp_host_pending;
    g_mp_host_pending = 0;
    return v;
}

int apps_mp_pick(int row) {
    if (row < 0 || row >= net_list_count()) return 0;
    g_mp_pick = row;
    /* protocol 19: its cars in use asked (a server with Unique Vehicle Check) */
    net_used_ask(row);
    return 1;
}

void apps_mp_used_skip(int on) {
    g_mp_used_skip = on;
}

void apps_mp_join_begin(void) {
    g_mp_join_pending = 1;
}

int apps_mp_join_pending(int clear) {
    int v = g_mp_join_pending;
    if (clear) g_mp_join_pending = 0;
    return v;
}

static int mp_join_picked(const char *password) {
    NetServerInfo si;
    char addr[64];
    if (g_mp_pick < 0 || !net_list_entry(g_mp_pick, &si, addr, sizeof(addr), 0)) {
        str_copy(g_msg, sizeof(g_msg), "No server selected");
        return 0;
    }
    /* The password typed on MULTI CLIENT PASSWORD ENTRY: its answer to the server's cookie (net.c), never itself. */
    net_join_password(password);
    if (!net_join_start(addr)) return 0;
    g_mp_join_pending = 1;
    return 1;
}

/* The join accepted (main.c, the server's series opened, its track picked): CLIENT TEAM SELECT with the series'
   vehicles, or NO_PLAYER_CARS_PAGE without any (sub_4E3B50, spec_multijoueur 3.5). 1 the team page is open. */
int apps_mp_team_select(void) {
    if (!g_cat || g_cat->vehicle_count <= 0) {
        nav_open("NO_PLAYER_CARS_PAGE");
        return 0;
    }
    g_mp_team = 1;
    nav_open("CLIENT TEAM SELECT");
    {
        /* ~MP Used Cars: the car of the profile another driver's on the server: said at once */
        char who[NET_NAME_MAX + 1];
        if (mp_used(content_selected_vehicle(g_cat), who, sizeof(who))) mp_used_message(who);
    }
    return 1;
}

void apps_mp_used_refused(void) {
    char who[NET_NAME_MAX + 1] = "";
    if (!mp_used(content_selected_vehicle(g_cat), who, sizeof(who))) who[0] = 0;
    mp_used_message(who);
}

/* Edit Grid (spec_multijoueur 8.4): the left pane filled with every car of the field in the vehicle list's order (its
   slots: the host's own car first), the right one emptied (sub_4C1390, at the page's entry). */
static void qual_fill(void) {
    int i, n = 0, s, k;
    for (k = 0; k < QUAL_N; k++) g_qual[0][k] = g_qual[1][k] = -2;
    if (!race_no_player()) g_qual[0][n++] = -1;
    for (s = 1; s < GAME_SLOTS && n < QUAL_N - 1; s++) {
        for (i = 0; i < ai_count(); i++) {
            if (ai_present(i) && ai_slot(i) == s) {
                g_qual[0][n++] = i;
                break;
            }
        }
    }
    g_qual_click_row = -1;
}

/* A double click's move (sub_4C1330 then sub_4CEA30): the row taken out of its pane, added at the other's end. */
static void qual_move(int pane, int row) {
    int n, c, k;
    for (n = 0; n < QUAL_N && g_qual[pane][n] != -2; n++) {
    }
    if (row < 0 || row >= n) return;
    c = g_qual[pane][row];
    memmove(&g_qual[pane][row], &g_qual[pane][row + 1], sizeof(int) * (size_t)(QUAL_N - 1 - row));
    g_qual[pane][QUAL_N - 1] = -2;
    for (k = 0; k < QUAL_N - 1 && g_qual[!pane][k] != -2; k++) {
    }
    g_qual[!pane][k] = c;
}

/* Accept (sub_4C1550): only once the left pane is empty; each car of the right pane takes its place in it as its
   qualifying place, the race's grid (race_grid_set), and the server notes the edit (its "New client joined after
   qualifying positions were manually edited" warning, sub_522420). */
static int qual_enact(void) {
    int n;
    if (g_qual[0][0] != -2) return 0;
    for (n = 0; n < QUAL_N && g_qual[1][n] != -2; n++) {
    }
    if (n <= 0) return 0;
    race_grid_set(g_qual[1], n);
    net_grid_edited();
    return 1;
}

/* "mpeditgrid=T" (main.c): stage 0 the page opened as its button opens it (the warm-up only), every car double-clicked
   from the left pane's end; stage 1 Accept. The panes and the grid then, in text. 1 done. */
static int widget_shown(const char *kind) {
    static Gizmo g;
    memset(&g, 0, sizeof(g));
    str_copy(g.kind, sizeof(g.kind), kind);
    return apps_widget_state(&g) == WIDGET_SHOWN;
}

int apps_test_editgrid(char *out, size_t cap, int stage) {
    size_t at;
    int p, k;
    if (stage == 0) {
        if (!widget_shown("APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS")) {
            snprintf(out, cap, "mpeditgrid: Edit Grid greyed (session %d)", race_session_kind());
            return 0;
        }
        apps_button("APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS");
        nav_open("MP HOST MODIFY QUALIFICATION ORDER");
        for (;;) {
            for (k = 0; k < QUAL_N && g_qual[0][k] != -2; k++) {
            }
            if (k == 0) break;
            g_qual_click_row = -1;
            qual_move(0, k - 1);
        }
    } else {
        if (!widget_shown("APP_BUTTON_MULTIPLAYERENACTQUALPOSITIONS")) {
            snprintf(out, cap, "mpeditgrid: Accept greyed");
            return 0;
        }
        apps_button("APP_BUTTON_MULTIPLAYERENACTQUALPOSITIONS");
    }
    at = (size_t)snprintf(out, cap, "mpeditgrid: stage %d", stage);
    for (p = 0; p < 2; p++) {
        at += (size_t)snprintf(out + at, at < cap ? cap - at : 0, "%s", p ? "; right pane:" : "; left pane:");
        for (k = 0; k < QUAL_N && g_qual[p][k] != -2 && at < cap; k++) {
            char name[64], team[8], cls[8];
            if (g_qual[p][k] < 0) apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
            else ai_driver(g_qual[p][k], name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
            at += (size_t)snprintf(out + at, cap - at, " %s", name);
        }
    }
    if (stage == 1 && at < cap) {
        int id[GAME_SLOTS + 1], n = race_grid_order(id, GAME_SLOTS);
        at += (size_t)snprintf(out + at, cap - at, "; the race's grid now:");
        for (k = 0; k < n && at < cap; k++) {
            char name[64], team[8], cls[8];
            if (id[k] < 0) apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
            else ai_driver(id[k], name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
            at += (size_t)snprintf(out + at, cap - at, " %d.%s", k + 1, name);
        }
    }
    return 1;
}

/* The multiplayer's buttons: 1 handled (-1: the OSC's actions skipped). */
static int mp_button(const char *kind) {
    if (str_eq(kind, "APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS")) {
        qual_fill();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYERENACTQUALPOSITIONS")) {
        if (!qual_enact()) return -1;
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_REFRESHGAMELIST")) {
        /* Refresh (sub_4C2300 -> sub_535950): the update of the list's type, the port's Internet list with the LAN. */
        g_mp_pick = -1;
        net_list_refresh();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_REFRESHGAMELISTSTOP")) {
        net_list_stop();
        return 1;
    }
    {
        /* the list's columns (sub_535BD0 through code 0 to 4: name, ping, circuit, players, the series) */
        static const char *const sorts[5] = {"APP_BUTTON_MULTIPLAYER_SORT_BY_NAME", "APP_BUTTON_MULTIPLAYER_SORT_BY_PING",
                                             "APP_BUTTON_MULTIPLAYER_SORT_BY_CIRCUIT", "APP_BUTTON_MULTIPLAYER_SORT_BY_PLAYERS",
                                             "APP_BUTTON_MULTIPLAYER_SORT_BY_RFM"};
        int s;
        for (s = 0; s < 5; s++) {
            if (str_eq(kind, sorts[s])) {
                g_mp_pick = -1;
                net_list_sort(s, 1);
                return 1;
            }
        }
    }
    if (str_eq(kind, "APP_BUTTON_TESTFIREWALL")) {
        /* the network settings' Hosting Test (sub_529A30), made by the port: another port node reaches the ports (net.c) */
        str_copy(g_msg, sizeof(g_msg), "Testing...");
        net_hosting_test();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_ADDSERVER")) {
        /* MULTIPLAYER ADD SERVER's ACCEPT: the address typed asked for its information (MatcherAddServer). */
        net_add_server(textinput_text("TEXTINPUT_MULTI_HOST_IP_ADDRESS"));
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_JOIN")) {
        /* LOAD GAME (and MULTI CLIENT PASSWORD ENTRY's OK): a server that needs a password asks for it first. */
        NetServerInfo si;
        if (race_active() && net_role() != NET_ROLE_NONE) {
            /* A multiplayer session loaded: back to its monitor, as the game's JOIN tab does then (sub_4BE390 case 10,
               spec_multijoueur 8.8.1); the session is left first to join another game. Never its server closed behind
               its players' backs (this machine's own server is not in the list). */
            apps_log("net: LOAD GAME with a multiplayer session loaded: back to its monitor (leave it first)");
            nav_open("MONITORPAGE");
            return -1;
        }
        if (g_mp_pick >= 0 && net_list_entry(g_mp_pick, &si, 0, 0, 0) && (si.bits & NET_SI_PASSWORD) &&
            !str_eq(nav_page() ? nav_page()->name : "", "MULTI CLIENT PASSWORD ENTRY")) {
            nav_open("MULTI CLIENT PASSWORD ENTRY");
            return -1;
        }
        mp_join_picked(textinput_text("TEXTINPUT_MULTIGAMEPASSWORD"));
        return -1;
    }
    if (strncmp(kind, "APP_BUTTON_MULTIPLAYER_CALL_VOTE_", 33) == 0 || str_eq(kind, "APP_BUTTON_MULTIPLAYER_VOTE_YES") ||
        str_eq(kind, "APP_BUTTON_MULTIPLAYER_VOTE_NO")) {
        /* VOTE_REMOTE_SERVER's calls and the monitors' VOTE YES / VOTE NO (spec_multijoueur 5.2.1): the game's /callvote
           and /vote sent to the server; BOOT and BAN name the driver picked in the grid. */
        net_vote_button(kind, g_grid_pick);
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_SEND_SETUP")) {
        /* The vote page's Setup (sub_4C2540 code 167): to the driver picked in the grid, else to everybody. */
        if (net_send_setup(g_grid_pick)) str_copy(g_msg, sizeof(g_msg), lang_tr("You sent a garage setup."));
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_REQUEST_REPLAY")) {
        /* The game's Request Replay (sub_4C2540 code 166): the server's replay asked (the download box follows). */
        net_request_replay();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_BOOKMARK")) {
        /* The vote page's Bookmark: the server joined, into bookmarks.xml (spec_multijoueur 3.6). */
        if (net_bookmark_add()) str_copy(g_msg, sizeof(g_msg), lang_tr("Bookmark"));
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_TEAMDRIVER") && g_mp_team) {
        /* CLIENT TEAM SELECT's LOAD CIRCUIT: the server's track loaded with the vehicle chosen (main.c, then the ready
           message, spec_multijoueur 8.2). */
        char who[NET_NAME_MAX + 1];
        if (!g_mp_used_skip && mp_used(content_selected_vehicle(g_cat), who, sizeof(who))) {
            /* ~MP Used Cars: another driver's car on the server, refused here: no track loaded for the server's refusal */
            mp_used_message(who);
            apps_log("mpused: LOAD CIRCUIT refused: the car is in use on the server");
            return -1;
        }
        g_mp_team = 0;
        g_request = APPS_REQ_LOAD_TRACK;
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_SETTINGSOKBUTTON")) {
        /* The rules page's LOAD CIRCUIT (spec_multijoueur 3.4): the track loaded as the circuit page's LOAD CIRCUIT
           does, then the server opens on it ("Starting Session..."). The player's series only in a folder of Mods: no
           server (the multiplayer reads the archives only, apps_mods_online). */
        if (g_folder_rfm[0]) {
            char line[200];
            snprintf(line, sizeof(line), "mpcreate: LOAD CIRCUIT refused: the series %s is a folder of Mods (offline only)", g_folder_rfm);
            apps_log(line);
            apps_set_message(folder_message());
        } else if (content_selected_track(g_cat)) {
            plr_scene(content_selected_track(g_cat));
            g_mp_host_pending = 1;
            g_request = APPS_REQ_LOAD_TRACK;
        } else {
            str_copy(g_msg, sizeof(g_msg), "No circuit selected");
        }
        return 1;
    }
    return 0;
}

/* The monitor's session buttons (spec_menus_seance_options 2.6), active in single player as in the game: Boot (the
   chosen row's AI car leaves), Add AI ("Could not generate AI opponent with filter ..." when none can join), Restart
   Race, Restart Weekend. 1 when the button was one of them. */
static int session_button(const char *kind) {
    /* In a multiplayer session only the server runs these (spec_multijoueur 3.6); its Boot of a client's car tells the
       client ("You have been booted", spec_multijoueur 5.3), its Add AI is announced to the clients. */
    if (net_role() == NET_ROLE_CLIENT && (str_eq(kind, "APP_BUTTON_MULTIPLAYER_KICK") || str_eq(kind, "APP_BUTTON_MULTIPLAYER_ADDAI") ||
                                          str_eq(kind, "APP_BUTTON_MULTIPLAYER_RESTART_RACE") || str_eq(kind, "APP_BUTTON_MULTIPLAYER_RESTART_EVENT"))) {
        /* step 5 (the port's): a client made administrator sends them to the server, sealed (net_admin_button) */
        if (net_admin_button(kind, g_grid_pick) && str_eq(kind, "APP_BUTTON_MULTIPLAYER_KICK")) {
            g_grid_pick = -2;
            g_lap_slot = -1;
        }
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_KICK")) {
        if (g_grid_pick >= 0 && !(net_role() == NET_ROLE_HOST && ai_remote(g_grid_pick) && net_boot_ai(g_grid_pick, ""))) race_boot(g_grid_pick);
        g_grid_pick = -2;
        g_lap_slot = -1;
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_ADDAI")) {
        if (race_add_ai() < 0) snprintf(g_msg, sizeof(g_msg), "Could not generate AI opponent with filter %s", apps_opponent_filter());
        else net_field_changed();
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_RESTART_RACE")) {
        race_restart_race();
        g_lap_slot = -1;
        return 1;
    }
    if (str_eq(kind, "APP_BUTTON_MULTIPLAYER_RESTART_EVENT")) {
        race_restart_weekend();
        g_lap_slot = -1;
        return 1;
    }
    return 0;
}

int apps_button(const char *kind) {
    const Rfm *rfm = current_rfm();
    const RfmSeason *rs = rfm && g_season >= 0 && g_season < rfm->season_count ? &rfm->seasons[g_season] : 0;
    int r;
    if (session_button(kind)) return 0;
    r = mp_button(kind);
    if (r) return r < 0 ? -1 : 0;
    /* Save and Delete of the setups page, before their OSC page. */
    if (garage_button(kind) < 0) return -1;
    r = replay_button(kind);
    if (r) return r < 0 ? -1 : 0;
    if (str_eq(kind, "APP_BUTTON_ADDCONTROLLER")) {
        /* Ok of NAME CONTROLLER (sub_4CEEB0): a new file, else "Controller file already exists" and the dialog stays
           (its CONTROLLER EXISTS PAGE is not in UI.OSC). */
        r = controls_preset_save(textinput_text("TEXTINPUT_NEWCONTROLLERNAME"));
        if (r == 0) str_copy(g_msg, sizeof(g_msg), lang_tr("Controller file already exists"));
        return r > 0 ? 0 : -1;
    }
    r = profile_button(kind);
    if (r) return r < 0 ? -1 : 0;
    if (str_eq(kind, "APP_BUTTON_CAREER_SELLVEHICLEFORCE")) {
        /* CAREER_VEHICLE_IN_ACTIVE_SEASON's OK (sub_4CEF70 type 122): every season not over whose player drives the
           vehicle is removed from the career (sub_471110), then the vehicle is sold. */
        const CatalogItem *car = content_selected_vehicle(g_cat);
        const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
        if (owned && deal_for(car)) {
            career_remove_seasons_using(&g_career, owned->file);
            refresh_upgrades();
            career_sell_vehicle(&g_career, deal_for(car), &g_upgrades, g_msg, sizeof(g_msg));
            g_career_gen++;
            if (g_cat->only_owned) refilter();
        }
        return 0;
    }
    if (str_eq(kind, "APP_BUTTON_CH_RESUMESEASON")) {
        /* NEXT RACE (sub_4C1890 -> sub_4BB5A0): the current race prepared; CAREER_NEXT_RACE shows its track. */
        season_prepare();
        return 0;
    }
    if (!rs) return 0;
    if (str_eq(kind, "APP_BUTTON_CH_SELECTSEASONCREATE")) {
        /* Create (sub_4EC550): no owned vehicle the season takes, or a season of that name running, opens its warning. */
        season_vehicles_update();
        if (g_sv_count == 0) {
            nav_open("CAREER_NO_VEHICLE_FOR_SEASON");
            return -1;
        }
        if (career_season_index(&g_career, rs->name, 2) >= 0) {
            nav_open("CAREER_OVERWRITE_SEASON_WARNING");
            return -1;
        }
        return 0;
    }
    if (str_eq(kind, "APP_BUTTON_CH_SELECTVEHICLE")) {
        /* CONTINUE keeps the season's vehicle (M). */
        int k = season_vehicle_pick();
        if (k < 0) return -1;
        g_season_vehicle = g_career.vehicles[g_sv_index[k]].id;
        return 0;
    }
    if (str_eq(kind, "APP_BUTTON_CH_NEWSEASON")) {
        /* CREATE SEASON: the season with the vehicle CONTINUE kept, the entry fee debited (spec_reglages E.3). */
        const OwnedVehicle *owned = 0;
        int i;
        for (i = 0; i < g_career.vehicle_count && !owned; i++) {
            if (g_career.vehicles[i].id == g_season_vehicle) owned = &g_career.vehicles[i];
        }
        if (!owned) {
            int k = season_vehicle_pick();
            if (k >= 0) owned = &g_career.vehicles[g_sv_index[k]];
        }
        if (owned) {
            /* The opponents drawn once (sub_471FE0 -> sub_471B20): N = the championship's Opponents option, among the
               season's Vehicle Filter, the season's vehicle taken (sub_4727F0). */
            const SettingDef *od = settings_find("APP_SPINBOX_CH_NUMOPPONENTS");
            int n = od ? (int)settings_get(od) : 0, got = 0, k;
            int *pick = xmalloc((size_t)(n > 0 ? n : 1) * sizeof(int));
            SeasonDrawn *drawn = xmalloc((size_t)(n > 0 ? n : 1) * sizeof(SeasonDrawn));
            char (*files)[256] = xmalloc((size_t)(n > 0 ? n : 1) * sizeof(*files));
            char classes[600], full[PATH_CAP], mine[256];
            const char *taken[1];
            season_vehicle_filter(rs, classes, sizeof(classes));
            pool_make(classes, 1);
            career_full_path(&g_career, owned->file, full, sizeof(full));
            taken[0] = full;
            if (n > 0) got = draw_from_pool(n, taken, 1, pick);
            for (k = 0; k < got; k++) {
                const CatalogItem *car = &g_cat->vehicles[pick[k]];
                char *p;
                /* VehiclesDir + the path found, in capitals, '\' (spec_championnat 13 No. 3). */
                career_relative_file(&g_career, car->path, files[k], sizeof(files[k]));
                for (p = files[k]; *p; p++) *p = (char)toupper((unsigned char)*p);
                drawn[k].driver = veh_driver(car);
                drawn[k].veh_file = files[k];
            }
            str_copy(mine, sizeof(mine), owned->file);
            g_pool_valid = 0;
            career_season_from_settings(&g_career);
            if (career_create_season(&g_career, rs->name, owned->id, g_player, mine, n, drawn, got)) {
                /* The entry fee of the season's block (no test of the funds here), saturated at the lowest int. */
                long long m = (long long)g_career.money - rs->entry_fee;
                g_career.money = m < INT32_MIN ? INT32_MIN : (int)m;
                g_career_gen++;
            }
            free(pick);
            free(drawn);
            free(files);
        }
    } else if (str_eq(kind, "APP_BUTTON_CH_SELECTSEASONRESUME")) {
        /* Resume (sub_4EC550 type 124): the first running season of that name becomes the current one; nothing is
           written (the championship options of the season left are kept in memory). */
        int i = career_season_index(&g_career, rs->name, 2);
        if (i < 0) return -1;
        career_season_from_settings(&g_career);
        g_career.cur_season = i;
        career_season_to_settings(&g_career);
        g_career_gen++;
    }
    return 0;
}

/* Test only ("champtest"): the rFm season of that name picked in the season list, with the first owned vehicle it
   takes (CONTINUE's). 0 when there is none or it cannot be picked. */
int apps_test_season(const char *name) {
    const Rfm *rfm = current_rfm();
    int i, k;
    for (i = 0; rfm && i < rfm->season_count; i++) {
        if (strcasecmp(rfm->seasons[i].name, name) != 0 || !season_pickable(i)) continue;
        g_season = i;
        season_vehicles_update();
        k = season_vehicle_pick();
        g_season_vehicle = k >= 0 ? g_career.vehicles[g_sv_index[k]].id : -1;
        return k >= 0;
    }
    return 0;
}

/* Test only: the current season in a line (status, race, session, the player's entry, the money, SEASONSTATUS, the
   standings' first rows). */
void apps_champ_test_line(char *out, size_t cap) {
    const CareerSeason *cs = career_current_season(&g_career);
    char status[64], pts[32];
    size_t n;
    int r;
    if (!cs) {
        snprintf(out, cap, " | no season, money %d", g_career.money);
        return;
    }
    season_status_text(status, sizeof(status));
    career_number(cs->entry[SEASON_PLAYER].points, 0, pts, sizeof(pts));
    n = (size_t)snprintf(out, cap, " | season \"%s\" st %d race %d sess %d over %d opp %d | status \"%s\" | player pts %s pos %d poles %d grid %d/%d | money %d | rows",
                         cs->name, cs->status, cs->current_race, cs->race_session, cs->race_over, career_season_opponents(cs), status, pts,
                         cs->entry[SEASON_PLAYER].points_pos, cs->entry[SEASON_PLAYER].poles, cs->entry[SEASON_PLAYER].orig_grid,
                         cs->entry[SEASON_PLAYER].cur_grid, g_career.money);
    standings_make();
    for (r = 0; r < g_stand_n && r < 4 && n < cap; r++) n += (size_t)snprintf(out + n, cap - n, " [%s]", g_stand_rows[r]);
}

/* The game closed: the profile's general save writes the career (sub_4ED5E0, spec_championnat 7). */
void apps_exit_save(void) {
    if (g_career.path[0]) career_save(&g_career);
}

/* Test only ("cchsave"): the career written again now. */
void apps_test_career_save(void) {
    if (g_career.path[0]) career_save(&g_career);
}

int apps_season_current(void) {
    return g_career.cur_season >= 0 && g_career.cur_season < g_career.season_count;
}

/* The tests of the vehicle and upgrade buttons, without their action (sub_46E860, sub_46F830, sub_46E880, sub_46FA70,
   sub_46E910 as landmarks): the game greys a button whose action would be refused. */
static int can_buy_vehicle(void) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    return car && !career_owned(&g_career, car->path) && g_career.experience >= car->unlock_experience &&
           g_career.money >= car->base_price && g_player[0];
}

static int upgrade_test(int action) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    refresh_upgrades();
    /* The game's tests (spec_physique_inventaire 3.4): any level of a type can be bought (an Incremental type's in order),
       an owned one sold (when its type has a ResaleValue) or installed; a class package's own (sub_4CF2A0). */
    if (g_up_type == UP_PKG) return career_package_test(&g_career, deal_for(car), &g_upgrades, action, g_up_level);
    return career_upgrade_test(&g_career, deal_for(car), &g_upgrades, action, g_up_type, g_up_level, 0, 0);
}

/* Hidden or greyed buttons (the classes' per-frame update in the game). Add a page's rules here. */
int apps_widget_state(const Gizmo *g) {
    const char *k = g->kind;
    /* NETWORK SETTINGS' CONNECTION TYPE, UPLOAD RATING and DOWNLOAD RATING (the declared connection, spec_multijoueur
       10.1): hidden, the modern network measures the line (~MP Net Rate, the author's choice of 4 December 2026). */
    if (str_eq(k, "APP_SPINBOX_MULTPLAY_CONNECTIONTYPE") || str_eq(k, "APP_SPINBOX_MULTPLAY_UPSTREAM") || str_eq(k, "APP_SPINBOX_MULTPLAY_DOWNSTREAM"))
        return WIDGET_HIDDEN;
    /* REPLAY MINIMIZED: PLAY REPLAY, Delete and Rename are hidden without a file to pick (sub_4D8880, sub_4C1A80);
       RENAME REPLAY's Accept also without a typed name (sub_4C3270). */
    if (str_eq(k, "APP_BUTTON_PLAYREPLAY") || str_eq(k, "APP_BUTTON_TODELETEREPLAY") || str_eq(k, "APP_BUTTON_REPLAYRENAMESELECT")) {
        if (!g_rp_listed) replay_files_refresh();
        return g_rp_count > 0 ? WIDGET_SHOWN : WIDGET_HIDDEN;
    }
    if (str_eq(k, "APP_BUTTON_REPLAYRENAMECONFIRM")) {
        return g_rp_count > 0 && textinput_text("TEXTINPUT_RENAMEREPLAY")[0] ? WIDGET_SHOWN : WIDGET_HIDDEN;
    }
    /* NAME CONTROLLER: Ok is hidden while the name is empty (sub_4C15A0). */
    if (str_eq(k, "APP_BUTTON_ADDCONTROLLER")) {
        return textinput_text("TEXTINPUT_NEWCONTROLLERNAME")[0] ? WIDGET_SHOWN : WIDGET_HIDDEN;
    }
    /* The tabs of the menu's controller pages are shown in the menus only, not with a session (sub_4C2A10); the
       pages of the session use plain buttons. */
    if (str_eq(k, "APP_BUTTON_ONLYSETUPPHASE")) return race_active() ? WIDGET_HIDDEN : WIDGET_SHOWN;
    /* The session's buttons (spec_menus_seance_options 2.6; updates sub_4D8370, sub_4D8A00, sub_4E3D20, sub_4D8DB0,
       sub_4D9110 and those of Restart Race / Weekend as landmarks), hidden as the game hides them. */
    if (strncmp(k, "APP_BUTTON_", 11) == 0) {
        int solo = g_game_mode >= GAME_MODE_PRACTICE && g_game_mode <= GAME_MODE_GRANDPRIX;
        if (!race_active()) g_grid_pick = -2, g_lap_slot = -1;
        if (str_eq(k, "APP_BUTTON_TOREALTIME")) return race_can_drive() ? WIDGET_SHOWN : WIDGET_HIDDEN;
        if (str_eq(k, "APP_BUTTON_FINISHSESSION"))
            return g_game_mode >= GAME_MODE_QUICKRACE && g_game_mode <= GAME_MODE_CHAMPIONSHIP && race_can_finish() ? WIDGET_SHOWN : WIDGET_HIDDEN;
        if (str_eq(k, "APP_BUTTON_NEXTSESSION"))
            return (g_game_mode == GAME_MODE_GRANDPRIX || g_game_mode == GAME_MODE_CHAMPIONSHIP) && race_can_next() ? WIDGET_SHOWN : WIDGET_HIDDEN;
        if (str_eq(k, "APP_BUTTON_MULTIPLAYER_KICK")) return solo && race_active() && g_grid_pick != -2 ? WIDGET_SHOWN : WIDGET_HIDDEN;
        if (str_eq(k, "APP_BUTTON_MULTIPLAYER_ADDAI"))
            return solo && race_can_add_ai() ? WIDGET_SHOWN : WIDGET_HIDDEN;
        if (str_eq(k, "APP_BUTTON_MULTIPLAYER_RESTART_RACE")) return race_active() && race_session_is_race() ? WIDGET_SHOWN : WIDGET_HIDDEN;
        if (str_eq(k, "APP_BUTTON_MULTIPLAYER_RESTART_EVENT"))
            return race_active() && !race_test_day() && !race_replay_mode_on() ? WIDGET_SHOWN : WIDGET_HIDDEN;
        /* Edit Grid (sub_4C3430): its entry only in the warm-up; Accept once the left pane is empty (sub_4C1540). */
        if (str_eq(k, "APP_BUTTON_GOTOMULTIPLAYERENACTQUALPOSITIONS"))
            return race_active() && race_session_kind() == 6 && net_role() != NET_ROLE_CLIENT ? WIDGET_SHOWN : WIDGET_DISABLED;
        if (str_eq(k, "APP_BUTTON_MULTIPLAYERENACTQUALPOSITIONS")) return g_qual[0][0] == -2 && g_qual[1][0] != -2 ? WIDGET_SHOWN : WIDGET_DISABLED;
    }
    if (strncmp(k, "APP_", 4) != 0) return WIDGET_SHOWN;
    /* Accept of a new profile: greyed while the name is empty (sub_4C1810). */
    if (str_eq(k, "APP_UNIQUE_BUTTON_ADDPROFILE") || str_eq(k, "APP_BUTTON_ADDPROFILE")) {
        return textinput_text("TEXTINPUT_NEWPROFILENAME")[0] ? WIDGET_SHOWN : WIDGET_DISABLED;
    }
    /* CAREER_SEASON_SELECT (sub_4CF510): Resume without a running season of the name picked, Create without a season
       picked. CONTINUE without a vehicle for the season (M). */
    if (str_eq(k, "APP_BUTTON_CH_SELECTSEASONRESUME")) {
        const Rfm *rfm = current_rfm();
        return season_pickable(g_season) && career_season_index(&g_career, rfm->seasons[g_season].name, 2) >= 0 ? WIDGET_SHOWN : WIDGET_DISABLED;
    }
    if (str_eq(k, "APP_BUTTON_CH_SELECTSEASONCREATE")) return season_pickable(g_season) ? WIDGET_SHOWN : WIDGET_DISABLED;
    /* NEXT RACE (sub_4CF600, each frame): hidden without a current season running (status 2). */
    if (str_eq(k, "APP_BUTTON_CH_RESUMESEASON")) {
        const CareerSeason *cs = career_current_season(&g_career);
        return cs && cs->status == 2 ? WIDGET_SHOWN : WIDGET_HIDDEN;
    }
    if (str_eq(k, "APP_BUTTON_CH_SELECTVEHICLE")) return season_vehicle_pick() >= 0 ? WIDGET_SHOWN : WIDGET_DISABLED;
    /* VEHICLE_PAGE and its tabs (sub_4CF2A0). */
    if (str_eq(k, "APP_BUTTON_CAREER_BUYVEHICLE")) return can_buy_vehicle() ? WIDGET_SHOWN : WIDGET_DISABLED;
    if (str_eq(k, "APP_BUTTON_CAREER_SELLVEHICLE")) {
        const CatalogItem *car = content_selected_vehicle(g_cat);
        return car && career_owned(&g_career, car->path) ? WIDGET_SHOWN : WIDGET_DISABLED;
    }
    if (str_eq(k, "APP_BUTTON_CAREER_BUYUPGRADE")) return upgrade_test(0) ? WIDGET_SHOWN : WIDGET_DISABLED;
    if (str_eq(k, "APP_BUTTON_CAREER_SELLUPGRADE")) return upgrade_test(1) ? WIDGET_SHOWN : WIDGET_DISABLED;
    if (str_eq(k, "APP_BUTTON_CAREER_INSTALLUPGRADE")) return upgrade_test(2) ? WIDGET_SHOWN : WIDGET_DISABLED;
    return WIDGET_SHOWN;
}

void apps_drag(const Gizmo *g, int w, int h, int x, int y, int start) {
    ListKind kind = list_kind(g->kind);
    if (kind != LIST_NONE) {
        ListGeom geom;
        list_geom(g, attr_of(g), w, h, &geom);
        if (start) {
            g_drag_scroll = g_scroll[kind];
            g_drag_y = y;
            g_drag_bar = !geom.has_bar ? 0 :
                         point_in(x, y, geom.ux, geom.uy, geom.uw, geom.uh) || point_in(x, y, geom.dx, geom.dy, geom.dw, geom.dh) ? 2 :
                         point_in(x, y, geom.bx - 2, geom.by, geom.bw + 4, geom.bh) ? 1 : 0;
            return;
        }
        prepare_rows(kind, g, &geom, 0);
        if (g_drag_bar == 1) {
            /* The bar: the same place as a tap there (list_click), down the bar down the list. */
            g_scroll[kind] = (g_row_count - visible_rows(&geom)) * (y - geom.by) / (geom.bh > 1 ? geom.bh : 1);
        } else if (!g_drag_bar) {
            g_scroll[kind] = g_drag_scroll + (g_drag_y - y) / geom.row_h;
        }
        clamp_scroll(kind, &geom);
    } else if (is_slider(g->kind) && !start) {
        /* The finger's drag: the thumb follows its x wherever it is, the garage's value given at each move. */
        SliderState *st = slider_state(g);
        st->held = 1;
        slider_follow(g, st, x, 1);
        if (garage_is_slider(g->kind)) slider_garage_apply(g, st);
    }
}

/* ---- the game's mouse (port choice ~Touch Gestures off; spec_pc_video 9.8) ----
   main.c keeps the widget pressed until the release and calls here at the press, at every frame held and at the
   release. A list: an arrow of its bar moves one line at the press and, held more than 0.25 s, one more every frame; its
   bar above or under the thumb moves a page (the lines shown); the thumb taken follows the cursor the same way (down the
   bar, down the list), even out of the list; a line is picked at the press; nothing drags the lines. A spinner: left of
   its first Offset_Pair a step back, right of it a step on (the garage's, the value between the arrows: left of the
   value back, right of it on, the value nothing), at the press (the profile list at the release), again 0.85 s after
   the press and every 0.05 s while held. A slider: taken by a press on its bar, it follows the cursor. A check box:
   switched by a press inside its square (its first two Offset_Pairs). The class's buttons wait for a release over them
   (main.c then calls apps_click). */
static struct {
    int arrow;    /* a list's arrow held: -1 up, 1 down */
    int thumb;    /* a list's thumb taken, grab the cursor's distance below its top */
    int grab;
    int bar;      /* a scroll box's bar held above (-1) or under (1) its thumb */
    float grab_u; /* a scroll box's thumb: the cursor's distance below its top */
    int spin;     /* a spinner's arrow pressed: -1, 1 (0: its value) */
    float spin_t; /* its clock (menumouse_spin_repeat) */
    int slider;   /* a slider taken */
} g_ptr;

/* A scroll box under the game's mouse (sub_503730, sub_503A40, sub_500FA0 as landmarks; spec_pc_video 9.8.11), its
   place in units: an arrow moves 10 units at the press and 10 more every frame it is held; its bar above or under the
   thumb 10 units every frame it is held, never past the place the cursor stands for; the thumb taken follows the
   cursor; a line is picked at the press. */
static int box_place(const ListGeom *geom, float y, int course) {
    float most = (float)box_most(geom);
    return (int)nearbyintf(y * most / (float)course);
}

static void box_pointer(ListKind kind, const Gizmo *g, const ListGeom *geom, const Attribute *a, int x, int y, int phase) {
    const FrameInfo *thumb = a && geom->thumb < a->frame_count ? &a->frames[geom->thumb] : 0;
    int th = thumb ? thumb->h : 20, course = geom->bh - th, most = box_most(geom), pos = box_pos(kind, geom);
    float top;
    if (course <= 0) course = 0x7FFFFFFF;
    top = (float)geom->by + (most > 0 ? (float)pos / (float)most * (float)course : 0.0f);
    if (phase == APPS_POINTER_PRESS) {
        if (geom->has_bar && point_in(x, y, geom->ux, geom->uy, geom->uw, geom->uh)) {
            g_ptr.arrow = -1;
            pos -= 10;
        } else if (geom->has_bar && point_in(x, y, geom->dx, geom->dy, geom->dw, geom->dh)) {
            g_ptr.arrow = 1;
            pos += 10;
        } else if (geom->has_bar && point_in(x, y, geom->bx, geom->by, geom->bw, geom->bh) && most > 0) {
            if ((float)y < top) {
                g_ptr.bar = -1;
                pos -= 10;
                if (pos < box_place(geom, (float)(y - geom->by), course)) pos = box_place(geom, (float)(y - geom->by), course);
            } else if ((float)y > top + (float)th) {
                g_ptr.bar = 1;
                pos += 10;
                if (pos > box_place(geom, (float)(y - th - geom->by), course)) pos = box_place(geom, (float)(y - th - geom->by), course);
            } else {
                g_ptr.thumb = 1;
                g_ptr.grab_u = (float)y - top;
            }
        } else if (point_in(x, y, geom->tx, geom->ty, geom->tw, geom->th)) {
            int index = (pos + y - geom->ty) / geom->row_h;
            if (index >= 0 && index < g_row_count && g_rows[index].type != ROW_PLAIN) {
                int opening = g_rows[index].type == ROW_FOLDER && !g_rows[index].open, depth = g_rows[index].depth;
                activate_row(kind, &g_rows[index]);
                if (opening) {
                    /* A folder opened: the box goes down by whole lines until its lines show, as many as the box holds
                       less one (sub_4D3950). */
                    int n = 0, most_lines = geom->th / geom->row_h - 1, bottom;
                    prepare_rows(kind, g, geom, 0);
                    while (index + 1 + n < g_row_count && g_rows[index + 1 + n].depth > depth) n++;
                    if (n > most_lines) n = most_lines;
                    bottom = (index + 1 + n) * geom->row_h;
                    pos = box_pos(kind, geom);
                    while (bottom - pos > geom->th) pos += geom->row_h;
                }
            }
            box_set(kind, geom, pos);
            return;
        }
    } else if (phase == APPS_POINTER_HELD) {
        if (g_ptr.arrow) {
            pos += 10 * g_ptr.arrow;
        } else if (g_ptr.thumb) {
            pos = box_place(geom, (float)(y - geom->by) - g_ptr.grab_u, course);
        } else if (g_ptr.bar < 0) {
            pos -= 10;
            if (pos < box_place(geom, (float)(y - geom->by), course)) pos = box_place(geom, (float)(y - geom->by), course);
        } else if (g_ptr.bar > 0) {
            pos += 10;
            if (pos > box_place(geom, (float)(y - th - geom->by), course)) pos = box_place(geom, (float)(y - th - geom->by), course);
        }
    }
    box_set(kind, geom, pos);
}

static int list_pointer(ListKind kind, const Gizmo *g, int w, int h, int x, int y, int phase, float held) {
    const Attribute *a = attr_of(g);
    ListGeom geom;
    int visible, most, ty, th, range;
    list_geom(g, a, w, h, &geom);
    if (scroll_box(kind)) {
        prepare_rows(kind, g, &geom, 0);
        box_pointer(kind, g, &geom, a, x, y, phase);
        return 1;
    }
    prepare_rows(kind, g, &geom, 0);
    visible = visible_rows(&geom);
    most = g_row_count - visible;
    range = list_thumb(kind, &geom, a, visible, &ty, &th);
    /* The game keeps the thumb at the nearest pixel (sub_4FE5D0), and the lines from the thumb at the nearest line. */
    if (most > 0 && range > 0) ty = geom.by + (int)((double)g_scroll[kind] / (double)most * (double)range + 0.5);
    if (phase == APPS_POINTER_PRESS) {
        if (geom.has_bar && point_in(x, y, geom.ux, geom.uy, geom.uw, geom.uh)) {
            g_scroll[kind]--;
            g_ptr.arrow = -1;
        } else if (geom.has_bar && point_in(x, y, geom.dx, geom.dy, geom.dw, geom.dh)) {
            g_scroll[kind]++;
            g_ptr.arrow = 1;
        } else if (geom.has_bar && point_in(x, y, geom.bx - 2, geom.by, geom.bw + 4, geom.bh)) {
            if (most > 0 && y < ty) {
                g_scroll[kind] -= visible;
            } else if (most > 0 && y > ty + th) {
                g_scroll[kind] += visible;
            } else if (most > 0) {
                g_ptr.thumb = 1;
                g_ptr.grab = y - ty;
            }
        } else if (y > g->y && y < g->y + h && (!geom.has_bar || x < geom.bx - 2)) {
            /* Left of the bar, the line at that height, kept among the lines shown (sub_4FE660). */
            int at = (y - geom.ty) / geom.row_h, index;
            if (at > visible - 1) at = visible - 1;
            if (at < 0) at = 0;
            index = g_scroll[kind] + at;
            if (index < g_row_count && g_rows[index].type != ROW_PLAIN) activate_row(kind, &g_rows[index]);
        }
    } else if (phase == APPS_POINTER_HELD) {
        if (g_ptr.thumb && most > 0) {
            int pos = y - g_ptr.grab - geom.by;
            if (pos > range) pos = range;
            if (pos < 0) pos = 0;
            g_scroll[kind] = range > 0 ? (int)((double)pos / (double)range * (double)most + 0.5) : 0;
        } else if (g_ptr.arrow && menumouse_list_repeat(held)) {
            g_scroll[kind] += g_ptr.arrow;
        }
    }
    clamp_scroll(kind, &geom);
    return 1;
}

/* The spinner's side under x: -1 back, 1 on, 0 its value (the garage's value box). */
static int spinner_side(const Gizmo *g, int w, int x) {
    const Attribute *a = attr_of(g);
    int rx = x - g->x, bx0, by0, bx1, by1, split = w / 2 - 15;
    if (value_box(a, &bx0, &by0, &bx1, &by1)) return rx < bx0 ? -1 : rx > bx1 ? 1 : 0;
    if (a && a->offset_count >= 4) split = a->offsets[0][0];
    return rx < split ? -1 : 1;
}

static int spinner_pointer(const Gizmo *g, int w, int x, int phase, float dt) {
    /* The player profile's list steps at the release, where the button is let go (sub_4E8B00). */
    int at_release = str_eq(g->kind, "APP_DROPDOWNSPINBOX_PLAYERPROFILE");
    if (phase == APPS_POINTER_PRESS) {
        if (garage_is_spinner(g->kind) && !garage_spin_live(g->kind)) return 0;
        g_ptr.spin = spinner_side(g, w, x);
        g_ptr.spin_t = 0.0f;
        if (g_ptr.spin) {
            if (!at_release) spin_step(g, g_ptr.spin);
            press(g, g_ptr.spin < 0 ? 3 : 4);
        }
    } else if (phase == APPS_POINTER_HELD && g_ptr.spin) {
        int n = menumouse_spin_repeat(&g_ptr.spin_t, dt);
        while (n-- > 0) spin_step(g, g_ptr.spin);
        press(g, g_ptr.spin < 0 ? 3 : 4);
    } else if (phase == APPS_POINTER_RELEASE && g_ptr.spin && at_release) {
        int side = spinner_side(g, w, x);
        if (side) spin_step(g, side);
    }
    return 1;
}

/* The game's drag and drop of a setup (the mouse; spec_pages_osc T8, spec_replay 14): held on the setups' list (the
   first frame held, its +0x3C, sub_4C2D70) the picked row's name (up to its tab) is dragged as a "Garage Setting File"
   with the icon G_File0000.bmp; let go over a folder of the folders' list (sub_4CFD90), Load (sub_4CF9B0), Delete
   (sub_4D0010) or Assign (sub_4D01F0), that widget takes it. */
static char g_drag_name[128];
static int g_drag_on;

static void setup_drag_begin(const Gizmo *g, int w, int x) {
    const char *row;
    char *tab;
    int pick = garage_file_picked();
    g_drag_on = 0;
    if (x >= g->x + w || pick < 0 || !(row = garage_file_row(pick)) || !row[0]) return;
    str_copy(g_drag_name, sizeof(g_drag_name), row);
    if ((tab = strchr(g_drag_name, '\t')) != 0) *tab = 0;
    g_drag_on = g_drag_name[0] != 0;
}

int apps_drag_active(void) {
    return g_drag_on;
}

void apps_drag_draw(int x, int y) {
    int iw, ih;
    if (g_drag_on && ui_surface_size("G_File0000.bmp", &iw, &ih)) ui_surface("G_File0000.bmp", x, y, iw, ih);
}

void apps_drop(const Gizmo *g, int w, int h, int x, int y) {
    int was = g_drag_on;
    g_drag_on = 0;
    if (!was || !g) return;
    if (str_eq(g->kind, "APP_BUTTON_GARAGE_LOADSETUP") || str_eq(g->kind, "APP_BUTTON_GARAGE_SETSETUPASDEFAULT")) {
        /* Load and Assign of the setup dragged: the picked one. */
        garage_click(g->kind);
    } else if (str_eq(g->kind, "APP_BUTTON_GARAGE_TODELETESETUP")) {
        garage_drop_delete();
    } else if (list_kind(g->kind) == LIST_SETUP_FOLDERS) {
        /* The folder of the row under the pointer. */
        ListGeom geom;
        list_geom(g, attr_of(g), w, h, &geom);
        prepare_rows(LIST_SETUP_FOLDERS, g, &geom, 0);
        if (point_in(x, y, geom.tx, geom.ty, geom.tw, geom.th)) {
            int index = (g_scroll[LIST_SETUP_FOLDERS] * geom.row_h + g_scroll_u[LIST_SETUP_FOLDERS] + y - geom.ty) / geom.row_h;
            if (index >= 0 && index < g_row_count && g_rows[index].type != ROW_PLAIN) garage_drop_folder(g_rows[index].id, g_drag_name);
        }
    } else {
        return;
    }
    g_refill[LIST_SETUP_FOLDERS] = g_refill[LIST_SETUP_FILES] = 1;
}

void apps_slider_track(const Gizmo *g, int *l, int *t, int *r, int *b) {
    slider_track(g, attr_of(g), l, t, r, b);
}

int apps_list_row_point(const Gizmo *g, int w, int h, int row, int *x, int *y) {
    ListKind kind = g ? list_kind(g->kind) : LIST_NONE;
    ListGeom geom;
    int top;
    if (kind == LIST_NONE) return 0;
    list_geom(g, attr_of(g), w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    if (row < 0 || row >= g_row_count) return 0;
    top = geom.ty + row * geom.row_h - box_pos(kind, &geom);
    if (top < geom.ty || top + geom.row_h > geom.ty + geom.th) return 0;
    *x = geom.tx + geom.tw / 2;
    *y = top + geom.row_h / 2;
    return 1;
}

int apps_pointer(const Gizmo *g, int w, int h, int x, int y, int phase, float held, float dt) {
    ListKind kind = list_kind(g->kind);
    const char *k = g->kind;
    int r = 1;
    if (phase == APPS_POINTER_PRESS) memset(&g_ptr, 0, sizeof(g_ptr));
    if (phase == APPS_POINTER_HELD && held == 0.0f && kind == LIST_SETUP_FILES) setup_drag_begin(g, w, x);
    if (kind != LIST_NONE) {
        r = list_pointer(kind, g, w, h, x, y, phase, held);
    } else if (strcasecmp(k, "GENERIC_TEXT_BOX") == 0) {
        text_box_pointer(g, y, phase);
    } else if (is_spinner(k)) {
        r = spinner_pointer(g, w, x, phase, dt);
    } else if (is_slider(k)) {
        /* The game's mouse: the press (sub_502120), the thumb following the cursor while held (sub_5021A0), the release
           (sub_4FDDB0), which the held widget gets wherever the cursor is. */
        if (phase == APPS_POINTER_PRESS) {
            r = slider_press(g, x, y);
            g_ptr.slider = r;
        } else if (phase == APPS_POINTER_HELD && g_ptr.slider) {
            slider_follow(g, slider_state(g), x, 1);
        } else if (phase == APPS_POINTER_RELEASE && g_ptr.slider) {
            slider_release(g);
        }
    } else if (is_check(k)) {
        if (phase == APPS_POINTER_PRESS && !check_locked(k)) {
            const Attribute *a = attr_of(g);
            if (!a || a->offset_count < 2 ||
                (x > g->x + a->offsets[0][0] && x < g->x + a->offsets[1][0] && y > g->y + a->offsets[0][1] && y < g->y + a->offsets[1][1])) {
                settings_step(settings_find(k), 1);
            }
        }
    } else if (strstr(k, "BUTTON") || strncmp(k, "APP_TOGGLE", 10) == 0) {
        /* A button: its look at the press, its action at a release over it (apps_click). */
        if (phase == APPS_POINTER_PRESS) press(g, 2);
        r = APPS_POINTER_BUTTON;
    } else if (phase == APPS_POINTER_PRESS) {
        /* Texts and pictures: as a press of the finger. */
        r = apps_click(g, w, h, x, y);
    }
    if (phase == APPS_POINTER_RELEASE) memset(&g_ptr, 0, sizeof(g_ptr));
    return r;
}

void apps_frame(void) {
    static SpinUpgradePick picks[UPG_TYPES];
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned;
    int i, n = 0;
    if (g_pressed_timer > 0) {
        g_pressed_timer--;
    }
    /* The wait for an input is over: its popup closes (Do_Last_Page). */
    if (g_control_popup && !controls_capturing()) {
        g_control_popup = 0;
        if (nav_is("POPUP_CONTROL_SET")) nav_back(1);
    }
    /* The garage: a new session is an arrival on the track, the tyres are recorded while driving. */
    garage_frame(race_active(), race_driving(), race_active() && race_session_is_race(), race_session_kind());
    {
        const char *line;
        while ((line = garage_take_log())[0]) apps_log(line);
    }
    if (g_profile_page && nav_page() == g_profile_page && !textinput_active()) {
        /* A birth date or location typed on the profile page goes to its player file. */
        const char *b = textinput_text("TEXTINPUT_BIRTHDATE"), *l = textinput_text("TEXTINPUT_LOCATION");
        if (strcmp(b, g_birth) != 0 || strcmp(l, g_location) != 0) {
            str_copy(g_birth, sizeof(g_birth), b);
            str_copy(g_location, sizeof(g_location), l);
            profile_set_text("DRIVER", "Birth Date", g_birth);
            profile_set_text("DRIVER", "Location", g_location);
            profile_save();
        }
    }
    if (g_qc_page && nav_page() == g_qc_page && !textinput_active()) {
        /* A quick chat message typed goes to the player file. */
        int n, changed = 0;
        for (n = 0; n < QUICK_CHATS; n++) {
            char kind[32], key[24];
            if (!(g_qc_mask & (1u << n))) continue;
            snprintf(kind, sizeof(kind), "TEXTINPUT_QUICKCHAT_%02d", n + 1);
            if (strcmp(textinput_text(kind), g_qc[n]) == 0) continue;
            str_copy(g_qc[n], sizeof(g_qc[n]), textinput_text(kind));
            quick_chat_key(n, key, sizeof(key));
            changed |= profile_set_text("CHAT", key, g_qc[n]);
        }
        if (changed) profile_save();
    }
    if (!car) {
        return;
    }
    /* The showroom's career overlay (sub_4D6980): purchased for an owned car, not_purchased for an unlocked one, locked
       otherwise. */
    spin_set_showroom_state(career_owned(&g_career, car->path) ? SHOWROOM_PURCHASED :
                            g_career.experience >= car->unlock_experience ? SHOWROOM_NOT_PURCHASED : SHOWROOM_LOCKED);
    refresh_upgrades();
    /* A new car settles the skin before its model is loaded below. */
    skin_follow(car);
    {
        /* The .svm header's vehicle: its VEH, VehicleClassSetting (the VEH's Classes) and upgrade types. */
        static char last[320];
        if (strcmp(last, car->path) != 0) {
            const char *types[UPG_TYPES];
            int counts[UPG_TYPES], k, nt = 0;
            for (k = 0; k < g_upgrades.type_count && k < UPG_TYPES; k++) {
                types[nt] = g_upgrades.types[k].name;
                counts[nt++] = g_upgrades.types[k].level_count;
            }
            garage_set_vehicle(car->path, car->classes, types, counts, nt);
            str_copy(last, sizeof(last), car->path);
        }
    }
    owned = career_owned(&g_career, car->path);
    for (i = 0; i < g_upgrades.type_count && n < UPG_TYPES; i++) {
        picks[n].type = g_upgrades.types[i].name;
        picks[n].level = career_level_installed(owned, g_upgrades.types[i].name);
        /* On the upgrades page the showroom shows the levels picked there (the game's list at unk_B1DB5C). */
        if (g_up_preview > 0 && str_eq(g_up_prev_car, car->path)) picks[n].level = g_up_prev[i];
        n++;
    }
    if (g_up_preview > 0) {
        g_up_preview--;
    }
    /* The showroom's car, the menu's vehicle, into the player's model. Not while a file plays (the Replay Studio): its
       track and cars were loaded as a frozen session, the player's model with the file's player car (spin_race_model),
       and the game draws each slot with its entry's VEH; no page of the studio has a showroom (the vehicle pictures,
       APP_PICTURE_VEHICLEDISPLAY and APP_PICTURE_MAINPAGEVEHICLEDISPLAY, are the menus'). Until 26 November 2026 the
       port synced it at every frame of the menus, the studio's pages included: a file whose player car was not the
       profile's (a run-only veh=) was played with the profile's car loaded into the player's model. */
    if (!race_replay_mode_on() && !g_dedicated) spin_sync(car->path, picks, n);
}

const char *apps_message(void) {
    return g_msg;
}

const char *apps_status(void) {
    return g_status;
}

int apps_test_series(const char *file) {
    int index = file && file[0] ? rfm_find(&g_rfms, file) : -1;
    if (index < 0) return 0;
    /* As the series list does, without writing the profile's choice (rfvita.ini): a test leaves it as it was. */
    if (index != g_rfm) open_mod(index);
    return 1;
}

int apps_test_vehicle(const char *file) {
    const CatalogItem *car = vehicle_named(file);
    /* The series' list only: the car must be one the rFm shows. */
    return car && content_select_vehicle(g_cat, car->path);
}

int apps_test_vehicle_source(const char *file, char *out, size_t cap) {
    const CatalogItem *car = vehicle_named(file);
    uint8_t *b = 0, sha[32];
    size_t n = 0;
    char arc[256] = "", hex[17];
    int k;
    if (!car || !read_file(car->path, &b, &n)) return 0;
    net_sha256(b, n, sha);
    free(b);
    for (k = 0; k < 8; k++) snprintf(hex + 2 * k, 3, "%02x", sha[k]);
    if (!modfs_archive_of(car->path, arc, sizeof(arc)) || !arc[0]) str_copy(arc, sizeof(arc), "a loose file");
    snprintf(out, cap, "%s (%u bytes, SHA-256 %s..., from %s)", car->path, (unsigned)n, hex, arc);
    return 1;
}

int apps_test_vehicle_click(const char *file) {
    const CatalogItem *car = vehicle_named(file);
    int r, first, end, k;
    Row row;
    if (!car || !g_cat) return 0;
    for (r = 0; r < g_cat->row_count; r++) {
        if (!content_team_range(g_cat, r, &first, &end)) continue;
        for (k = first; k < end; k++) {
            if (&g_cat->vehicles[g_cat->visible[k]] != car) continue;
            /* its team's line in the tree, then its own line in the vehicle list, as the pointer does */
            memset(&row, 0, sizeof(row));
            row.type = ROW_LEAF;
            row.id = r;
            activate_row(LIST_VEHICLE_TREE, &row);
            if (g_cat->row_pick == r) {
                char msg[sizeof(g_msg)];
                str_copy(msg, sizeof(msg), g_msg);
                row.id = k - first;
                activate_row(LIST_VEHICLE_FILES, &row);
                /* (the tree's own refusal kept when the line says nothing more) */
                if (!g_msg[0]) str_copy(g_msg, sizeof(g_msg), msg);
            }
            return content_selected_vehicle(g_cat) == car;
        }
    }
    return 0;
}

int apps_mp_used_chosen(void) {
    return mp_used(content_selected_vehicle(g_cat), 0, 0);
}

void apps_skin_line(char *out, size_t cap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const SkinEntry *e;
    unsigned total, most;
    int lists, n, k;
    size_t len;
    content_skin_stats(&lists, &total, &most);
    if (!car) {
        snprintf(out, cap, "skin: no car");
        return;
    }
    skin_follow(car);
    n = content_skins(car, &e);
    len = (size_t)snprintf(out, cap, "skin: %s: %d entries, current \"%s\"", car->stem, n, g_skin);
    for (k = 0; k < n && len < cap; k++) {
        char desc[160], *c;
        snprintf(desc, sizeof(desc), "Painted by: %s|%s", e[k].painter, e[k].lines);
        for (c = desc; *c; c++) {
            if (*c == '\n') *c = '|';
        }
        len += (size_t)snprintf(out + len, cap - len, "; %s%s label \"%s\" desc \"%s\"", strcasecmp(e[k].path, g_skin) == 0 ? "*" : "",
                                e[k].path, e[k].label, desc);
    }
    if (len < cap) {
        snprintf(out + len, cap - len, "; lists %d built in %u us (longest %u us)", lists, total, most);
    }
}

void apps_catalog_report(void (*log)(const char *line)) {
    char line[1024];
    int r, owned_only;
    content_scan_report(line, sizeof(line));
    log(line);
    if (!g_cat) return;
    owned_only = g_cat->only_owned;
    g_cat->only_owned = 0;
    for (r = 0; r < g_rfms.count; r++) {
        const Rfm *rfm = &g_rfms.items[r];
        char names[24][48];
        int counts[24], kinds = 0, i, k;
        size_t n;
        rfm_set_current(rfm);
        content_filter(g_cat, rfm, owned_test, 0);
        for (i = 0; i < g_cat->visible_count; i++) {
            const char *cat = g_cat->vehicles[g_cat->visible[i]].category;
            char top[48];
            size_t len = strcspn(cat, ",");
            if (len >= sizeof(top)) len = sizeof(top) - 1;
            memcpy(top, cat, len);
            top[len] = 0;
            for (k = 0; k < kinds && strcasecmp(names[k], top) != 0; k++) {
            }
            if (k == kinds && kinds < 24) {
                str_copy(names[kinds], sizeof(names[0]), top);
                counts[kinds++] = 0;
            }
            if (k < kinds) counts[k]++;
        }
        n = (size_t)snprintf(line, sizeof(line), "catalog: %s: %d cars, %d tracks, %d tree rows;", rfm->name, g_cat->visible_count,
                             g_cat->visible_track_count, g_cat->row_count);
        for (k = 0; k < kinds && n < sizeof(line); k++) {
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %d", names[k][0] ? names[k] : "-", counts[k]);
        }
        log(line);
        content_filter_report(line, sizeof(line));
        log(line);
    }
    g_cat->only_owned = owned_only;
    rfm_set_current(current_rfm());
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
    {
        /* Every vehicle's skins at once (the menu makes them one car at a time): counts, time, control values of
           spec_modeles_voiture 6.4.5. */
        static const char *const k_probe[] = {"NSC06_01", "ADVAN_L25", "r_Trainer12", "rF305", "rfactor_20", "Proton01", "GTS_13",
                                             "form06_01", "evoivtrck_01"};
        int none = 0, one = 0, more = 0, i, lists;
        unsigned total, most;
        for (i = 0; i < g_cat->vehicle_count; i++) {
            const SkinEntry *e;
            int n = content_skins(&g_cat->vehicles[i], &e), k;
            if (n == 0) none++;
            else if (n == 1) one++;
            else more++;
            for (k = 0; k < (int)(sizeof(k_probe) / sizeof(k_probe[0])); k++) {
                if (strcasecmp(g_cat->vehicles[i].stem, k_probe[k]) == 0) {
                    snprintf(line, sizeof(line), "skins: %s: %d entries%s%s%s%s%s%s%s", g_cat->vehicles[i].stem, n, n ? ", " : "",
                             n ? e[0].path : "", n ? " label \"" : "", n ? e[0].label : "", n ? "\" painter \"" : "", n ? e[0].painter : "",
                             n ? "\"" : "");
                    log(line);
                }
            }
        }
        content_skin_stats(&lists, &total, &most);
        snprintf(line, sizeof(line), "skins: %d vehicles: %d with none, %d with one, %d with more; %d lists in %u ms (longest %u us)",
                 g_cat->vehicle_count, none, one, more, lists, total / 1000u, most);
        log(line);
    }
}

/* Emulator test "feeltest" (autotest.txt; PORTING "Generated feelers"): every VEH the scan of an installed series
   accepts (content_filter of each rFm; the VEH tested under the series that takes it with the deepest VehiclesDir,
   its own mod's, with that series' VehiclesDir and TBC registry: under another, <VEHDIR> misses its files, in the game
   too), its race model loaded as an opponent's (Opponent Detail, its textures left aside) and
   its physics read as an AI car's (phys_def_load): a line each on its collision feelers, then the totals. Every car must
   end with the game's 13 feelers, none with 0. One model at a time; the next car of the same folder and GEN keeps it.
   only: a part of the path the VEH must hold (case ignored), empty for all. parts ("parttest"): a line more for each
   piece the car can lose. */
static int has_text(const char *hay, const char *needle);

/* matsurvey's PART: one of the parts joined by '+' (A+B+C) in the path. */
static int has_any(const char *hay, const char *list) {
    char one[64];
    const char *p = list;
    while (*p) {
        size_t n = strcspn(p, "+");
        if (n > 0 && n < sizeof(one)) {
            memcpy(one, p, n);
            one[n] = 0;
            if (has_text(hay, one)) return 1;
        }
        p += n;
        if (*p == '+') p++;
    }
    return 0;
}

void apps_feeler_test(void (*log)(const char *line), const char *only, int parts) {
    char line[600], prev_dir[PATH_CAP] = "", prev_gen[96] = "";
    signed char *best;
    void *car;
    int i, r, n = 0, series = 0, all13 = 0, none = 0, short_of = 0, no_model = 0, unread = 0, no_body = 0;
    int read_total = 0, gen_total = 0, gen_cars = 0, wing_cars = 0;
    uint64_t t0 = thread_now_us();
    if (!g_cat || g_cat->vehicle_count <= 0) {
        log("feeltest: no catalog");
        return;
    }
    best = malloc((size_t)g_cat->vehicle_count);
    car = malloc((size_t)phys_state_bytes());
    if (!best || !car || g_rfms.count > 127) {
        free(best);
        free(car);
        log("feeltest: no memory");
        return;
    }
    memset(best, -1, (size_t)g_cat->vehicle_count);
    for (r = 0; r < g_rfms.count; r++) {
        rfm_set_current(&g_rfms.items[r]);
        content_filter(g_cat, &g_rfms.items[r], owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            if (!content_vehicle_accepted(&g_cat->vehicles[i])) continue;
            if (best[i] < 0 || strlen(g_rfms.items[r].vehicles_dir) > strlen(g_rfms.items[(int)best[i]].vehicles_dir))
                best[i] = (signed char)r;
            if (parts) {
                /* Each series' cars, for the census of its pieces (the car's lines come under the series that takes it with
                   the deepest VehiclesDir). */
                const char *shown = strstr(g_cat->vehicles[i].path, "Vehicles/");
                snprintf(line, sizeof(line), "parttest series [%s] takes %s", g_rfms.items[r].name, shown ? shown + 9 : g_cat->vehicles[i].path);
                log(line);
            }
        }
    }
    for (r = 0; r < g_rfms.count; r++) {
        const Rfm *rfm = &g_rfms.items[r];
        rfm_set_current(rfm);
        spin_set_vehicles_dir(rfm->vehicles_dir);
        content_filter(g_cat, rfm, owned_test, 0);
        series++;
        for (i = 0; i < g_cat->vehicle_count; i++) {
            const CatalogItem *v = &g_cat->vehicles[i];
            const char *shown = strstr(v->path, "Vehicles/");
            char dir[PATH_CAP], gen[96];
            int body, ok, on = 0, rd = 0, gn = 0, wg = 0, model = 0;
            if (best[i] != r) continue;
            if (only && only[0] && !has_text(v->path, only)) continue;
            n++;
            parent_of(v->path, dir, sizeof(dir));
            if (!spin_veh_graphics(v->path, gen, sizeof(gen))) gen[0] = 0;
            if (strcmp(dir, prev_dir) != 0 || strcasecmp(gen, prev_gen) != 0) spin_drop_bodies();
            str_copy(prev_dir, sizeof(prev_dir), dir);
            str_copy(prev_gen, sizeof(prev_gen), gen);
            spin_bodies_begin();
            body = spin_load_body(v->path);
            phys_defs_clear();
            ok = phys_def_load(v->path, body, car);
            if (ok) on = phys_def_feelers(phys_state_def(car), &rd, &gn, &wg, &model);
            if (!body) no_body++;
            if (!ok) unread++;
            else if (on == 13) all13++;
            else if (on == 0) none++;
            else short_of++;
            if (ok && !model) no_model++;
            read_total += rd;
            gen_total += gn;
            gen_cars += gn > 0;
            wing_cars += wg;
            snprintf(line, sizeof(line), "feeltest %d [%s] %s: body %d, %s", n, rfm->name, shown ? shown + 9 : v->path, body,
                     ok ? phys_def_feelers_note(phys_state_def(car)) : "physics unreadable");
            log(line);
            if (parts && ok) {
                /* "parttest" (PORTING "Detached parts: what can come off, and the pieces' centring (the game's rule)"): each piece the car can lose,
                   its instance's GMT pivot and its centred origin, their distance to the body's box surface, and what the
                   damage measures it from with its threshold and draw. */
                int bit;
                for (bit = 0; bit < PHYS_GONE_N; bit++) {
                    SpinPieceInfo pi;
                    PhysPartDamage pd;
                    if (!spin_piece_info(body, bit, &pi) || !phys_state_part_damage(car, bit, &pd)) continue;
                    snprintf(line, sizeof(line),
                             "parttest %d [%s] %s: %s pivot (%.3f %.3f %.3f) centred (%.3f %.3f %.3f)%s, to the body's sides %.3f -> %.3f m; "
                             "damage point (%.3f %.3f %.3f)%s, threshold %.0f, draw %.2f, radius %.2f + %.6f J up to %.2f; body z %.3f to %.3f; with wheel %d; farthest vertex %.2f -> %.2f m",
                             n, rfm->name, shown ? shown + 9 : v->path, pi.name, pi.pivot0[0], pi.pivot0[1], pi.pivot0[2], pi.origin[0],
                             pi.origin[1], pi.origin[2], pi.turned ? " (turned GMT)" : "", pi.edge0, pi.edge, pd.pos[0], pd.pos[1], pd.pos[2],
                             pd.from_file ? " (damage file)" : "", pd.detach, pd.random, pd.radius_add, pd.radius_mult, pd.radius_max,
                             pi.body_lo[2], pi.body_hi[2], pd.with_wheel, pi.reach0, pi.reach);
                    log(line);
                }
            }
        }
        /* A series' models go before the next series' VehiclesDir. */
        spin_drop_bodies();
        prev_dir[0] = 0;
    }
    phys_defs_clear();
    rfm_set_current(current_rfm());
    spin_set_vehicles_dir(current_rfm() ? current_rfm()->vehicles_dir : "");
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
    snprintf(line, sizeof(line),
             "feeltest done: %d VEH accepted by %d series; 13 feelers %d, none %d, between %d, physics unreadable %d, no race model %d "
             "(no model loaded %d); feelers read %d, generated %d (in %d cars), top rear on the rear wing in %d cars; %u s",
             n, series, all13, none, short_of, unread, no_model, no_body, read_total, gen_total, gen_cars, wing_cars,
             (unsigned)((thread_now_us() - t0) / 1000000u));
    log(line);
    free(best);
    free(car);
}

/* ---- port tool "carsurvey" (autotest.txt; "carsurvey=PART": only the VEH whose path holds PART) ----
   Every VEH a series accepts, under the series that takes it with the deepest VehiclesDir (feeltest's), that series'
   archive chosen (modfs_select) as when the game opens it: each car loaded as the game loads it for a session, no texel
   and no sample read: its VEH's files found by the game's rule (veh_ref_find), its race model's files and textures
   through its GEN's window (spin_survey), its livery, its lamps and mirrors (spin_survey_lamps), its physics
   (phys_def_load) and tyre file, its cameras (race_survey_cams), its sounds (sound_survey: the .sfx and every sample,
   found the game's way or only the port's, taken or refused by audio_probe), and every line its load wrote in the log.
   A block a car in <port folder>/carsurvey.txt, then the totals by cause and the names missing most often. */

typedef struct SvCount {
    char *name;
    int cars, last;
} SvCount;

typedef struct Survey {
    char *buf;
    size_t n, cap;
    int car;
    /* this car's counts */
    int files, files_missing, tex, tex_missing, skin_missing, paths_missing, paths_full, mas_missing, mas_full;
    int snd, snd_missing, snd_port, snd_refused, snd_long, sfx_missing, logs;
    SvCount *miss;
    int nmiss, capmiss;
} Survey;

static void sv_add(Survey *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void sv_add(Survey *s, const char *fmt, ...) {
    va_list ap;
    int k;
    if (s->n + 4096 > s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 65536;
        while (cap < s->n + 4096) cap *= 2;
        s->buf = xrealloc(s->buf, cap);
        s->cap = cap;
    }
    va_start(ap, fmt);
    k = vsnprintf(s->buf + s->n, s->cap - s->n - 2, fmt, ap);
    va_end(ap);
    if (k < 0) k = 0;
    if ((size_t)k > s->cap - s->n - 3) k = (int)(s->cap - s->n - 3);
    s->n += (size_t)k;
    s->buf[s->n++] = '\r';
    s->buf[s->n++] = '\n';
}

/* A name missing, counted once a car (the table of the most frequent). */
static void sv_miss(Survey *s, const char *kind, const char *name) {
    char key[200];
    int i;
    snprintf(key, sizeof(key), "%s %s", kind, name);
    for (i = 0; i < s->nmiss; i++) {
        if (strcasecmp(s->miss[i].name, key) == 0) {
            if (s->miss[i].last != s->car) s->miss[i].cars++;
            s->miss[i].last = s->car;
            return;
        }
    }
    if (s->nmiss == s->capmiss) {
        s->capmiss = s->capmiss ? s->capmiss * 2 : 256;
        s->miss = xrealloc(s->miss, (size_t)s->capmiss * sizeof(SvCount));
    }
    s->miss[s->nmiss].name = xstrdup(key);
    s->miss[s->nmiss].cars = 1;
    s->miss[s->nmiss].last = s->car;
    s->nmiss++;
}

static Survey *g_sv;

static void sv_log(const char *line) {
    if (g_sv && line) {
        g_sv->logs++;
        sv_add(g_sv, "  log: %s", line);
    }
}

static void sv_spin(void *ctx, int kind, const char *name, const char *where) {
    Survey *s = ctx;
    static const char *const what[] = {"file", "texture", "livery", "SearchPath", "MASFile"};
    if (kind == SPIN_SURVEY_FILE) {
        /* A model (GMT) missing counts; another name is one the load tries among others (a gauge's .dds then .tga, the
           mirror's MIRROR.DDS then MIRROR.BMP): listed, not counted. */
        size_t nl = strlen(name);
        int gmt = nl > 4 && strcasecmp(name + nl - 4, ".gmt") == 0;
        s->files++;
        s->files_missing += !where && gmt;
        if (!where && !gmt) {
            sv_add(s, "  file %s: not in the window (a name tried among others)", name);
            return;
        }
    } else if (kind == SPIN_SURVEY_TEX) {
        s->tex++;
        s->tex_missing += !where;
    } else if (kind == SPIN_SURVEY_SKIN) {
        s->skin_missing += !where;
    } else if (kind == SPIN_SURVEY_PATH) {
        s->paths_missing += !where;
        s->paths_full += where && strcmp(where, "FULL") == 0;
    } else if (kind == SPIN_SURVEY_MAS) {
        s->mas_missing += !where;
        s->mas_full += where && strcmp(where, "FULL") == 0;
    }
    /* Files and textures found: counted, not listed; the rest listed. */
    if (!where) {
        sv_add(s, "  %s %s: MISSING", what[kind], name);
        sv_miss(s, what[kind], name);
    } else if (kind != SPIN_SURVEY_FILE && kind != SPIN_SURVEY_TEX) {
        sv_add(s, "  %s %s: %s", what[kind], name, where);
    }
}

static void sv_sound(void *ctx, const SoundSurveyItem *it) {
    Survey *s = ctx;
    if (it->kind == SOUND_SURVEY_BANK) {
        s->sfx_missing += !it->where;
        sv_add(s, "  sfx: Sounds=%s -> %s", it->name, it->where ? it->where : "NOT FOUND (default.sfx alone)");
        if (!it->where) sv_miss(s, "sfx", it->name);
        return;
    }
    if (it->kind == SOUND_SURVEY_DEFAULTS) {
        sv_add(s, "  sfx: default.sfx -> %s", it->where ? it->where : "none");
        return;
    }
    if (it->kind == SOUND_SURVEY_UPGRADES) {
        sv_add(s, "  sfx: %s SFX= lines of its upgrade levels (%s)", it->name, it->why);
        return;
    }
    if (it->kind == SOUND_SURVEY_LONG) {
        s->snd_long++;
        sv_add(s, "  sfx line longer than the port keeps (%d bytes): %s=%s", SFX_PATH - 1, it->name, it->why);
        return;
    }
    s->snd++;
    if (it->kind == SOUND_SURVEY_MISSING) {
        s->snd_missing++;
        sv_miss(s, "sample", it->name);
        sv_add(s, "  sound %s: %s: MISSING", it->slot, it->name);
    } else {
        s->snd_port += it->kind == SOUND_SURVEY_PORT;
        s->snd_refused += it->why != 0;
        if (it->why) sv_miss(s, "refused", it->name);
        sv_add(s, "  sound %s: %s -> %s%s%s%s", it->slot, it->name, it->where, it->kind == SOUND_SURVEY_PORT ? " (ONLY THE PORT'S WAY)" : "",
               it->why ? ": REFUSED, " : "", it->why ? it->why : "");
    }
}

/* A key's value in a VEH or HDV text: the first line whose key (before '=', its blanks off) is key, without case; the
   value without its quotes, its // comment and its blanks. */
static int sv_value(const char *text, const char *key, char *out, size_t cap) {
    const char *p = text;
    size_t k = strlen(key);
    out[0] = 0;
    while (p && *p) {
        const char *e = strchr(p, '\n'), *q = p, *eq;
        size_t n = e ? (size_t)(e - p) : strlen(p);
        while (*q == ' ' || *q == '\t') q++;
        eq = memchr(q, '=', n - (size_t)(q - p));
        if (eq) {
            const char *ke = eq;
            while (ke > q && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
            if ((size_t)(ke - q) == k && strncasecmp(q, key, k) == 0) {
                char *cut;
                size_t m = n - (size_t)(eq + 1 - p);
                if (m >= cap) m = cap - 1;
                memcpy(out, eq + 1, m);
                out[m] = 0;
                if ((cut = strstr(out, "//")) != 0) *cut = 0;
                for (cut = out; *cut; cut++) {
                    if (*cut == '"' || *cut == '\r') *cut = ' ';
                }
                str_copy(out, cap, str_trim(out));
                return 1;
            }
        }
        p = e ? e + 1 : 0;
    }
    return 0;
}

/* A VEH key's file as the game finds it (spec_shared 1: the name, ext added without a dot, from the VEH's folder up
   to VehiclesDir). */
static void sv_ref(Survey *s, const char *veh_path, const CatalogItem *v, const char *key, const char *ext, const char *dflt, int *missing) {
    char dir[PATH_CAP], path[PATH_CAP];
    const char *val = content_field(v, key);
    char raw[160] = "";
    if (!val || !val[0]) {
        /* not a key the catalogue keeps: read from the VEH */
        uint8_t *text = 0;
        size_t size = 0;
        if (read_file(veh_path, &text, &size)) {
            sv_value((const char *)text, key, raw, sizeof(raw));
            free(text);
        }
        val = raw;
    }
    if (!val[0] && !dflt) return;
    parent_of(veh_path, dir, sizeof(dir));
    if (veh_ref_find(dir, vref_vehicles_dir(), val[0] ? val : dflt, ext, path, sizeof(path))) {
        sv_add(s, "  veh %s=%s -> %s", key, val[0] ? val : dflt, path);
    } else {
        (*missing)++;
        sv_add(s, "  veh %s=%s: MISSING (from the VEH's folder up to VehiclesDir %s)", key, val[0] ? val : dflt, vref_vehicles_dir());
        sv_miss(s, key, val[0] ? val : dflt);
    }
}

static int sv_count_order(const void *a, const void *b) {
    const SvCount *x = a, *y = b;
    return y->cars - x->cars;
}

void apps_car_survey(void (*log)(const char *line), const char *only) {
    static const char *const keys[][3] = {{"HDVehicle", ".hdv", 0}, {"Graphics", ".gen", 0}, {"Spinner", ".gen", 0}, {"Upgrades", ".ini", 0},
                                          {"Cockpit", ".ini", 0}, {"Sounds", ".sfx", 0}, {"Cameras", ".cam", "default.cam"},
                                          {"HeadPhysics", ".ini", 0}};
    char line[1600], out_path[PATH_CAP], prev_dir[PATH_CAP] = "", prev_gen[96] = "";
    signed char *best;
    void *car;
    Survey sv;
    int i, r, k, n = 0;
    /* the cars with each cause */
    int c_ref = 0, c_body = 0, c_file = 0, c_tex = 0, c_skin = 0, c_path = 0, c_full = 0, c_mas = 0, c_phys = 0, c_tbc = 0, c_head = 0, c_glow = 0;
    int c_brake = 0, c_cam = 0, c_sfx = 0, c_snd = 0, c_port = 0, c_ref_s = 0, c_long = 0, c_log = 0;
    long t_files = 0, t_fmiss = 0, t_tex = 0, t_tmiss = 0, t_snd = 0, t_smiss = 0, t_sport = 0, t_sref = 0;
    uint64_t t0 = thread_now_us();
    void (*was_log)(const char *) = g_log_fn;
    if (!g_cat || g_cat->vehicle_count <= 0) {
        log("carsurvey: no catalog");
        return;
    }
    best = malloc((size_t)g_cat->vehicle_count);
    car = malloc((size_t)phys_state_bytes());
    if (!best || !car || g_rfms.count > 127) {
        free(best);
        free(car);
        log("carsurvey: no memory");
        return;
    }
    memset(&sv, 0, sizeof(sv));
    snprintf(out_path, sizeof(out_path), "%s/carsurvey.txt", plat_port_dir());
    fs_remove(out_path);
    memset(best, -1, (size_t)g_cat->vehicle_count);
    for (r = 0; r < g_rfms.count; r++) {
        rfm_set_current(&g_rfms.items[r]);
        content_filter(g_cat, &g_rfms.items[r], owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            if (!content_vehicle_accepted(&g_cat->vehicles[i])) continue;
            if (best[i] < 0 || strlen(g_rfms.items[r].vehicles_dir) > strlen(g_rfms.items[(int)best[i]].vehicles_dir)) best[i] = (signed char)r;
        }
    }
    g_sv = &sv;
    for (r = 0; r < g_rfms.count; r++) {
        const Rfm *rfm = &g_rfms.items[r];
        rfm_set_current(rfm);
        /* The series' archive, as when the game opens this series. */
        modfs_select(rfm->path, log, 0);
        spin_set_vehicles_dir(rfm->vehicles_dir);
        content_filter(g_cat, rfm, owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            const CatalogItem *v = &g_cat->vehicles[i];
            const char *shown = strstr(v->path, "Vehicles/");
            char dir[PATH_CAP], gen[96], lamps[1200], cams[900], tbc[160] = "", tbc_path[PATH_CAP] = "";
            const SkinEntry *skins = 0;
            int body, ok, ref_missing = 0, nskins, same;
            if (best[i] != r) continue;
            if (only && only[0] && !has_text(v->path, only)) continue;
            n++;
            sv.car = n;
            sv.files = sv.files_missing = sv.tex = sv.tex_missing = sv.skin_missing = sv.paths_missing = sv.paths_full = 0;
            sv.mas_missing = sv.mas_full = sv.snd = sv.snd_missing = sv.snd_port = sv.snd_refused = sv.snd_long = sv.sfx_missing = 0;
            sv.logs = 0;
            sv_add(&sv, "car %d [%s] %s", n, rfm->name, shown ? shown + 9 : v->path);
            for (k = 0; k < (int)(sizeof(keys) / sizeof(keys[0])); k++) sv_ref(&sv, v->path, v, keys[k][0], keys[k][1], keys[k][2], &ref_missing);
            {
                /* The livery the VEH names (DefaultLivery, in its folder) and the skins the menus list. */
                const char *liv = content_field(v, "DefaultLivery");
                char path[PATH_CAP];
                parent_of(v->path, dir, sizeof(dir));
                nskins = content_skins(v, &skins);
                if (liv && liv[0]) {
                    /* As a model's texture is looked for (spin.c texture_files): the name's stem with .DDS, then the name. */
                    char dds[200], *dot;
                    str_copy(dds, sizeof(dds) - 5, liv);
                    dot = strrchr(dds, '.');
                    if (dot && !strchr(dot, '\\') && !strchr(dot, '/')) *dot = 0;
                    strcat(dds, ".DDS");
                    if (resolve_from(dir, dds, path, sizeof(path)) || resolve_from(dir, liv, path, sizeof(path)))
                        sv_add(&sv, "  veh DefaultLivery=%s -> %s; %d skins listed", liv, path, nskins);
                    else {
                        sv.skin_missing++;
                        sv_miss(&sv, "DefaultLivery", liv);
                        sv_add(&sv, "  veh DefaultLivery=%s: MISSING in the VEH's folder; %d skins listed", liv, nskins);
                    }
                } else {
                    sv_add(&sv, "  veh DefaultLivery: none; %d skins listed", nskins);
                }
            }
            if (!spin_veh_graphics(v->path, gen, sizeof(gen))) gen[0] = 0;
            same = strcmp(dir, prev_dir) == 0 && strcasecmp(gen, prev_gen) == 0;
            if (!same) spin_drop_bodies();
            str_copy(prev_dir, sizeof(prev_dir), dir);
            str_copy(prev_gen, sizeof(prev_gen), gen);
            /* Every line the load writes goes into the car's block. */
            glview_set_log(sv_log);
            g_log_fn = sv_log;
            spin_survey(sv_spin, &sv);
            spin_bodies_begin();
            body = spin_load_body(v->path);
            spin_survey(0, 0);
            phys_defs_clear();
            ok = phys_def_load(v->path, body, car);
            sound_survey(g_root, v->path, 0, sv_sound, &sv);
            race_survey_cams(v->path, cams, sizeof(cams));
            glview_set_log(was_log);
            g_log_fn = was_log;
            if (same) sv_add(&sv, "  model: the previous car's (the same folder and GEN: not read again)");
            sv_add(&sv, "  model: body %d, GEN %s: %d files asked of its window (%d missing), %d textures (%d missing; no texel read)", body,
                   gen[0] ? gen : "?", sv.files, sv.files_missing, sv.tex, sv.tex_missing);
            spin_survey_lamps(body, lamps, sizeof(lamps));
            sv_add(&sv, "  lamps: %s", lamps);
            {
                /* The HDV's TireBrand, found in the series' TBC registry (spec_shared 1.1.3). */
                char hdv[PATH_CAP];
                uint8_t *text = 0;
                size_t size = 0;
                const char *hv = content_field(v, "HDVehicle");
                if (hv && hv[0] && veh_ref_find(dir, vref_vehicles_dir(), hv, ".hdv", hdv, sizeof(hdv)) && read_file(hdv, &text, &size)) {
                    sv_value((const char *)text, "TireBrand", tbc, sizeof(tbc));
                    free(text);
                }
                if (tbc[0] && !vref_tbc_find(tbc, tbc_path, sizeof(tbc_path))) tbc_path[0] = 0;
            }
            sv_add(&sv, "  physics: %s; TireBrand=%s -> %s", ok ? "read" : "UNREADABLE", tbc[0] ? tbc : "(none)",
                   tbc[0] ? (tbc_path[0] ? tbc_path : "NOT IN THE SERIES' TBC FILES") : "-");
            if (tbc[0] && !tbc_path[0]) sv_miss(&sv, "TireBrand", tbc);
            sv_add(&sv, "  cams: %s", cams);
            {
                int head = 0, glow_missing = 0, brake = 0;
                head = strstr(lamps, " head:") != 0;
                brake = strstr(lamps, " brake:") != 0;
                glow_missing = strstr(lamps, "NO glow mesh") != 0;
                c_head += !head && body > 0;
                c_brake += !brake && body > 0;
                c_glow += glow_missing;
            }
            c_ref += ref_missing > 0;
            c_body += body <= 0;
            c_file += sv.files_missing > 0;
            c_tex += sv.tex_missing > 0;
            c_skin += sv.skin_missing > 0;
            c_path += sv.paths_missing > 0;
            c_full += sv.paths_full + sv.mas_full > 0;
            c_mas += sv.mas_missing > 0;
            c_phys += !ok;
            c_tbc += tbc[0] && !tbc_path[0];
            c_cam += strstr(cams, "NOT FOUND") != 0;
            c_sfx += sv.sfx_missing > 0;
            c_snd += sv.snd_missing > 0;
            c_port += sv.snd_port > 0;
            c_ref_s += sv.snd_refused > 0;
            c_long += sv.snd_long > 0;
            c_log += sv.logs > 0;
            t_files += sv.files;
            t_fmiss += sv.files_missing;
            t_tex += sv.tex;
            t_tmiss += sv.tex_missing;
            t_snd += sv.snd;
            t_smiss += sv.snd_missing;
            t_sport += sv.snd_port;
            t_sref += sv.snd_refused;
            sv_add(&sv, "  summary: VEH files missing %d, model %s, files missing %d, textures missing %d, livery missing %d, SearchPath missing %d, "
                        "MASFile missing %d, window full %d, physics %s, TBC %s, sfx %s, samples %d (missing %d, only the port's way %d, refused %d), "
                        "long sfx lines %d, log lines %d",
                   ref_missing, body > 0 ? "loaded" : "NOT LOADED", sv.files_missing, sv.tex_missing, sv.skin_missing, sv.paths_missing,
                   sv.mas_missing, sv.paths_full + sv.mas_full, ok ? "read" : "UNREADABLE", tbc[0] && !tbc_path[0] ? "NOT FOUND" : "ok",
                   sv.sfx_missing ? "NOT FOUND" : "found", sv.snd, sv.snd_missing, sv.snd_port, sv.snd_refused, sv.snd_long, sv.logs);
            fs_append(out_path, sv.buf, sv.n);
            sv.n = 0;
        }
        spin_drop_bodies();
        prev_dir[0] = 0;
    }
    g_sv = 0;
    phys_defs_clear();
    rfm_set_current(current_rfm());
    modfs_select(current_rfm() ? current_rfm()->path : "", log, 0);
    spin_set_vehicles_dir(current_rfm() ? current_rfm()->vehicles_dir : "");
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
    sv_add(&sv, "totals: %d cars; the cars with each cause:", n);
    sv_add(&sv, "  a VEH file missing (HDVehicle, Graphics, Spinner, Upgrades, Cockpit, Sounds, Cameras, HeadPhysics) %d", c_ref);
    sv_add(&sv, "  no race model loaded %d", c_body);
    sv_add(&sv, "  a file of the GEN's window missing %d (%ld of %ld asked)", c_file, t_fmiss, t_files);
    sv_add(&sv, "  a texture missing %d (%ld of %ld asked)", c_tex, t_tmiss, t_tex);
    sv_add(&sv, "  the livery missing %d", c_skin);
    sv_add(&sv, "  a SearchPath folder missing %d, a MASFile missing %d, the window full %d", c_path, c_mas, c_full);
    sv_add(&sv, "  no head lamp instance %d, no brake lamp instance %d, a lamp without its glow mesh %d", c_head, c_brake, c_glow);
    sv_add(&sv, "  physics unreadable %d, the TireBrand not among the series' TBC %d", c_phys, c_tbc);
    sv_add(&sv, "  the .cam or the cockpit file not found %d", c_cam);
    sv_add(&sv, "  the .sfx not found %d; a sample missing %d (%ld of %ld), found only the port's way %d (%ld), refused %d (%ld); an sfx line cut %d", c_sfx,
           c_snd, t_smiss, t_snd, c_port, t_sport, c_ref_s, t_sref, c_long);
    sv_add(&sv, "  lines in the log while loading %d", c_log);
    if (sv.nmiss) {
        qsort(sv.miss, (size_t)sv.nmiss, sizeof(SvCount), sv_count_order);
        sv_add(&sv, "missing, by the number of cars (%d names):", sv.nmiss);
        for (i = 0; i < sv.nmiss; i++) sv_add(&sv, "  %d cars: %s", sv.miss[i].cars, sv.miss[i].name);
    }
    fs_append(out_path, sv.buf, sv.n);
    for (i = 0; i < sv.nmiss; i++) free(sv.miss[i].name);
    free(sv.miss);
    free(sv.buf);
    free(best);
    free(car);
    snprintf(line, sizeof(line),
             "carsurvey done: %d cars in %s; VEH file missing %d, no model %d, window file missing %d, texture missing %d, livery %d, SearchPath %d, "
             "MASFile %d, full %d, no head lamp %d, no glow %d, physics %d, TBC %d, cams %d, sfx %d, sample missing %d, port-only %d, refused %d, "
             "cut %d; %u s",
             n, out_path, c_ref, c_body, c_file, c_tex, c_skin, c_path, c_mas, c_full, c_head, c_glow, c_phys, c_tbc, c_cam, c_sfx, c_snd, c_port,
             c_ref_s, c_long, (unsigned)((thread_now_us() - t0) / 1000000u));
    log(line);
}

/* ---- port tool "soundsurvey" (autotest.txt; "soundsurvey=PART": only the VEH whose path holds PART; with "soundall"
   every VEH the current series accepts, under it, instead of each under the series that takes it with the deepest
   VehiclesDir) ----
   The sounds of every accepted VEH as a session's load reads them (sound_survey: no sample read), the series' archive
   chosen (modfs_select) as when the game opens it: the .sfx, the default.sfx, then each sample of both views with its
   gain, the step of the reading that named it (default.sfx, the car's .sfx, an upgrade's SFX= line) and where it is
   found (the game's way, only the port's, nowhere, or a file audio_probe refuses), for the player's car (P: the
   player's levels, none installed) and for an AI (A: its AIUpgradeClass), the AI's lines only when they differ. A block
   a car in <port folder>/soundsurvey.txt, then the totals (tools/soundsurvey_diff.py compares two runs). */

typedef struct SsCount {
    long named, game, port, missing, refused, origin[3];
} SsCount;

typedef struct SsCar {
    Survey *sv;
    char *buf;
    size_t n, cap;
    SsCount c;
    int sfx_missing;
} SsCar;

static void ss_put(SsCar *s, const char *line) {
    size_t k = strlen(line);
    if (s->n + k + 3 > s->cap) {
        s->cap = (s->n + k + 3) * 2;
        s->buf = xrealloc(s->buf, s->cap);
    }
    memcpy(s->buf + s->n, line, k);
    s->n += k;
    s->buf[s->n++] = '\r';
    s->buf[s->n++] = '\n';
    s->buf[s->n] = 0;
}

static void ss_note(void *ctx, const SoundSurveyItem *it) {
    SsCar *s = ctx;
    char line[700];
    if (it->kind == SOUND_SURVEY_BANK) {
        s->sfx_missing = !it->where;
        snprintf(line, sizeof(line), "sfx: Sounds=%s -> %s", it->name, it->where ? it->where : "NOT FOUND");
        ss_put(s, line);
        return;
    }
    if (it->kind == SOUND_SURVEY_DEFAULTS) {
        snprintf(line, sizeof(line), "default.sfx: %s", it->where ? it->where : "none");
        ss_put(s, line);
        return;
    }
    if (it->kind == SOUND_SURVEY_UPGRADES) {
        snprintf(line, sizeof(line), "upgrades: %s SFX= lines (%s)", it->name, it->why);
        ss_put(s, line);
        return;
    }
    if (it->kind == SOUND_SURVEY_LONG) {
        snprintf(line, sizeof(line), "long: %s=%s", it->name, it->why);
        ss_put(s, line);
        return;
    }
    s->c.named++;
    s->c.origin[it->origin[0] == 'u' ? 2 : it->origin[0] == 's' ? 1 : 0]++;
    if (it->kind == SOUND_SURVEY_MISSING) {
        s->c.missing++;
        snprintf(line, sizeof(line), "%s: %s x%.2f [%s] MISSING", it->slot, it->name, (double)it->gain, it->origin);
    } else if (it->why) {
        s->c.refused++;
        snprintf(line, sizeof(line), "%s: %s x%.2f [%s] REFUSED %s (%s)", it->slot, it->name, (double)it->gain, it->origin, it->why, it->where);
    } else if (it->kind == SOUND_SURVEY_PORT) {
        s->c.port++;
        snprintf(line, sizeof(line), "%s: %s x%.2f [%s] port %s", it->slot, it->name, (double)it->gain, it->origin, it->where);
    } else {
        s->c.game++;
        snprintf(line, sizeof(line), "%s: %s x%.2f [%s] game", it->slot, it->name, (double)it->gain, it->origin);
    }
    ss_put(s, line);
}

static void ss_total(Survey *sv, const char *who, const SsCount *c) {
    sv_add(sv, "  %s: %ld samples named (by default.sfx %ld, by the car's .sfx %ld, by an upgrade's SFX= line %ld): found the game's way %ld, "
               "only the port's way %ld, missing %ld, refused %ld",
           who, c->named, c->origin[0], c->origin[1], c->origin[2], c->game, c->port, c->missing, c->refused);
}

static void ss_add(SsCount *t, const SsCount *c) {
    int k;
    t->named += c->named;
    t->game += c->game;
    t->port += c->port;
    t->missing += c->missing;
    t->refused += c->refused;
    for (k = 0; k < 3; k++) t->origin[k] += c->origin[k];
}

void apps_sound_survey(void (*log)(const char *line), const char *only, int all) {
    char line[700], out_path[PATH_CAP];
    signed char *best;
    Survey sv;
    SsCar p, a;
    SsCount tp, ta;
    int i, r, n = 0, c_sfx = 0, c_diff = 0, c_miss = 0, c_ref = 0, c_port = 0;
    uint64_t t0 = thread_now_us();
    if (!g_cat || g_cat->vehicle_count <= 0) {
        log("soundsurvey: no catalog");
        return;
    }
    best = malloc((size_t)g_cat->vehicle_count);
    if (!best || g_rfms.count > 127) {
        free(best);
        log("soundsurvey: no memory");
        return;
    }
    memset(&sv, 0, sizeof(sv));
    memset(&p, 0, sizeof(p));
    memset(&a, 0, sizeof(a));
    memset(&tp, 0, sizeof(tp));
    memset(&ta, 0, sizeof(ta));
    snprintf(out_path, sizeof(out_path), "%s/soundsurvey.txt", plat_port_dir());
    fs_remove(out_path);
    memset(best, -1, (size_t)g_cat->vehicle_count);
    for (r = 0; r < g_rfms.count; r++) {
        if (all && &g_rfms.items[r] != current_rfm()) continue;
        rfm_set_current(&g_rfms.items[r]);
        content_filter(g_cat, &g_rfms.items[r], owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            if (!content_vehicle_accepted(&g_cat->vehicles[i])) continue;
            if (best[i] < 0 || strlen(g_rfms.items[r].vehicles_dir) > strlen(g_rfms.items[(int)best[i]].vehicles_dir)) best[i] = (signed char)r;
        }
    }
    for (r = 0; r < g_rfms.count; r++) {
        const Rfm *rfm = &g_rfms.items[r];
        int any = 0;
        for (i = 0; i < g_cat->vehicle_count && !any; i++) any = best[i] == r;
        if (!any) continue;
        rfm_set_current(rfm);
        /* The series' archive, as when the game opens this series. */
        modfs_select(rfm->path, log, 0);
        spin_set_vehicles_dir(rfm->vehicles_dir);
        content_filter(g_cat, rfm, owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            const CatalogItem *v = &g_cat->vehicles[i];
            const char *shown = strstr(v->path, "Vehicles/");
            if (best[i] != r) continue;
            if (only && only[0] && !has_text(v->path, only)) continue;
            n++;
            p.n = a.n = 0;
            memset(&p.c, 0, sizeof(p.c));
            memset(&a.c, 0, sizeof(a.c));
            sound_survey(g_root, v->path, 0, ss_note, &p);
            sound_survey(g_root, v->path, 1, ss_note, &a);
            sv_add(&sv, "car %d [%s] %s", n, rfm->name, shown ? shown + 9 : v->path);
            {
                /* The player's lines, then the AI's when they differ. */
                const char *q = p.buf ? p.buf : "";
                while (*q) {
                    const char *e = strstr(q, "\r\n");
                    size_t k = e ? (size_t)(e - q) : strlen(q);
                    sv_add(&sv, "  P %.*s", (int)k, q);
                    q += k + (e ? 2 : 0);
                }
                if (p.n != a.n || (p.n && memcmp(p.buf, a.buf, p.n) != 0)) {
                    q = a.buf ? a.buf : "";
                    c_diff++;
                    while (*q) {
                        const char *e = strstr(q, "\r\n");
                        size_t k = e ? (size_t)(e - q) : strlen(q);
                        sv_add(&sv, "  A %.*s", (int)k, q);
                        q += k + (e ? 2 : 0);
                    }
                } else {
                    sv_add(&sv, "  A as P");
                }
            }
            c_sfx += p.sfx_missing;
            c_miss += p.c.missing + a.c.missing > 0;
            c_ref += p.c.refused + a.c.refused > 0;
            c_port += p.c.port + a.c.port > 0;
            ss_add(&tp, &p.c);
            ss_add(&ta, &a.c);
            if (sv.n > (1u << 20)) {
                fs_append(out_path, sv.buf, sv.n);
                sv.n = 0;
            }
        }
    }
    rfm_set_current(current_rfm());
    modfs_select(current_rfm() ? current_rfm()->path : "", log, 0);
    spin_set_vehicles_dir(current_rfm() ? current_rfm()->vehicles_dir : "");
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
    sv_add(&sv, "totals: %d cars%s; the .sfx not found %d; the AI's sounds differ from the player's %d; a sample missing %d, refused %d, found only "
                "the port's way %d",
           n, all ? " (the current series alone)" : "", c_sfx, c_diff, c_miss, c_ref, c_port);
    ss_total(&sv, "player", &tp);
    ss_total(&sv, "AI", &ta);
    fs_append(out_path, sv.buf, sv.n);
    free(sv.buf);
    free(p.buf);
    free(a.buf);
    free(best);
    snprintf(line, sizeof(line), "soundsurvey done: %d cars in %s; .sfx not found %d, AI differs %d, a sample missing %d, refused %d, port-only %d; %u s",
             n, out_path, c_sfx, c_diff, c_miss, c_ref, c_port, (unsigned)((thread_now_us() - t0) / 1000000u));
    log(line);
}

/* ---- port tool "upsurvey" (autotest.txt; "upsurvey=PART": only the VEH whose path holds PART) ----
   Every accepted VEH under the series that takes it with the deepest VehiclesDir (as soundsurvey), the series' archive
   chosen: its HDV merged with its upgrade levels as a session's load merges it, for the player's car (P: the player's
   levels, none installed) and an AI (A: its AIUpgradeClass), without a track: the upgrade types read and their levels,
   the HDV= lines added, the mass, the largest power and torque, the tyres and the engine, a hash of the merged text. A
   car a block in <port folder>/upsurvey.txt; tools/upsurvey_diff.py compares two runs. */
static void us_line(Survey *sv, const char *who, const PhysUpSurvey *u, int ok) {
    if (!ok) {
        sv_add(sv, "  %s HDV not read", who);
        return;
    }
    sv_add(sv, "  %s hash=%08x lines=%d mass=%.1f power=%.1fkW@%.0f torque=%.1fNm@%.0f tyres=%s engine=%s types=%d %s", who, u->hash, u->lines,
           (double)u->mass, u->power / 1000.0, u->power_at * 9.549296585513721, u->torque, u->torque_at * 9.549296585513721, u->tyres,
           u->engine, u->types, u->levels);
}

void apps_upgrade_survey(void (*log)(const char *line), const char *only) {
    static PhysUpSurvey up, ua;
    char line[700], out_path[PATH_CAP];
    signed char *best;
    Survey sv;
    int i, r, n = 0, diff = 0;
    uint64_t t0 = thread_now_us();
    if (!g_cat || g_cat->vehicle_count <= 0) {
        log("upsurvey: no catalog");
        return;
    }
    best = malloc((size_t)g_cat->vehicle_count);
    if (!best || g_rfms.count > 127) {
        free(best);
        log("upsurvey: no memory");
        return;
    }
    memset(&sv, 0, sizeof(sv));
    snprintf(out_path, sizeof(out_path), "%s/upsurvey.txt", plat_port_dir());
    fs_remove(out_path);
    memset(best, -1, (size_t)g_cat->vehicle_count);
    for (r = 0; r < g_rfms.count; r++) {
        rfm_set_current(&g_rfms.items[r]);
        content_filter(g_cat, &g_rfms.items[r], owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            if (!content_vehicle_accepted(&g_cat->vehicles[i])) continue;
            if (best[i] < 0 || strlen(g_rfms.items[r].vehicles_dir) > strlen(g_rfms.items[(int)best[i]].vehicles_dir)) best[i] = (signed char)r;
        }
    }
    /* No track, no installed level. */
    phys_set_track("");
    phys_set_upgrades(0, 0, 0);
    for (r = 0; r < g_rfms.count; r++) {
        const Rfm *rfm = &g_rfms.items[r];
        int any = 0;
        for (i = 0; i < g_cat->vehicle_count && !any; i++) any = best[i] == r;
        if (!any) continue;
        rfm_set_current(rfm);
        modfs_select(rfm->path, log, 0);
        spin_set_vehicles_dir(rfm->vehicles_dir);
        content_filter(g_cat, rfm, owned_test, 0);
        for (i = 0; i < g_cat->vehicle_count; i++) {
            const CatalogItem *v = &g_cat->vehicles[i];
            const char *shown = strstr(v->path, "Vehicles/");
            int okp, oka;
            if (best[i] != r) continue;
            if (only && only[0] && !has_text(v->path, only)) continue;
            n++;
            okp = phys_up_survey(v->path, 0, &up);
            oka = phys_up_survey(v->path, 1, &ua);
            sv_add(&sv, "car %d [%s] %s", n, rfm->name, shown ? shown + 9 : v->path);
            us_line(&sv, "P", &up, okp);
            if (okp != oka || up.hash != ua.hash || strcmp(up.levels, ua.levels) != 0) {
                us_line(&sv, "A", &ua, oka);
                diff++;
            } else {
                sv_add(&sv, "  A as P");
            }
            if (sv.n > (1u << 20)) {
                fs_append(out_path, sv.buf, sv.n);
                sv.n = 0;
            }
        }
    }
    rfm_set_current(current_rfm());
    modfs_select(current_rfm() ? current_rfm()->path : "", log, 0);
    spin_set_vehicles_dir(current_rfm() ? current_rfm()->vehicles_dir : "");
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
    sv_add(&sv, "totals: %d cars; the AI's merged HDV differs from the player's %d", n, diff);
    fs_append(out_path, sv.buf, sv.n);
    free(sv.buf);
    free(best);
    snprintf(line, sizeof(line), "upsurvey done: %d cars in %s; AI differs %d; %u s", n, out_path, diff, (unsigned)((thread_now_us() - t0) / 1000000u));
    log(line);
}

/* ---- port tool "tracksurvey" (autotest.txt; "tracksurvey=PART": only the tracks whose GDB path holds PART,
   "PART1+PART2" any of them, "-PART" none that holds it) ----
   Every track of the catalogue loaded as a session loads it (track_load, without a car), under its own archive's series
   when it takes it, else the first series that does (its archive chosen, as the player would choose the series; a track
   no series takes, under none), at the
   profile's Track Detail: what the scene's reading made of it (track.h, track_survey_write) in
   <port folder>/tracksurvey/<n>.txt, a line a track in <port folder>/tracksurvey.txt; tools/tracksurvey_diff.py
   compares two runs and makes the table of the anomalies. */
static void ts_out(void *ctx, const char *line) {
    sv_add((Survey *)ctx, "%s", line);
}

static void ts_track(void (*log)(const char *line), const CatalogItem *t, const Rfm *rfm, int n, const char *dir, const char *sum_path) {
    Survey sv;
    TrackSurveyCounts c;
    char path[PATH_CAP], line[900];
    uint64_t t0 = thread_now_us();
    int ok;
    memset(&sv, 0, sizeof(sv));
    snprintf(path, sizeof(path), "%s/%03d.txt", dir, n);
    fs_remove(path);
    track_survey_begin(1);
    ok = track_load(t->path, 0, 0);
    sv_add(&sv, "track %d %s [series %s, %s] Track Detail %d: %s", n, t->path, rfm ? rfm->name : "none", modfs_selected()[0] ? modfs_selected() : "no archive chosen",
           (int)settings_value("Track Detail", 2), ok ? "loaded" : track_status());
    memset(&c, 0, sizeof(c));
    if (ok) track_survey_write(ts_out, &sv, &c);
    fs_append(path, sv.buf, sv.n);
    free(sv.buf);
    snprintf(line, sizeof(line),
             "track %03d %s [%s] %s: inst %d lines %d absent-files %d read %d loaded %d absent %d unread %d empty %d windows-missing %d maps %d maps-missing %d maps-unread %d "
             "coll %d nodraw P/Q/W/R %d/%d/%d/%d why scn/session/trigger/unloaded/far-lod/other %d/%d/%d/%d/%d/%d places %d no-ground %d "
             "under-ground %d in-walls %d on-objects %d off-path %d path-points %d (%u ms)\r\n",
             n, t->path, rfm ? rfm->name : "none", ok ? "loaded" : "NOT LOADED", c.instances, c.mesh_lines, c.lines_absent, c.read, c.loaded,
             c.absent, c.unread, c.empty, c.windows_missing, c.maps, c.maps_missing, c.maps_unread, c.coll_insts, c.nodraw[0], c.nodraw[1], c.nodraw[2], c.nodraw[3],
             c.nodraw_why[0], c.nodraw_why[1], c.nodraw_why[2], c.nodraw_why[3], c.nodraw_why[4], c.nodraw_why[5], c.places, c.no_ground,
             c.under_ground, c.in_walls, c.on_objects, c.off_path, c.path_points, (unsigned)((thread_now_us() - t0) / 1000u));
    fs_append(sum_path, line, strlen(line));
    track_survey_begin(0);
    track_unload();
    line[strlen(line) - 2] = 0;
    log(line);
}

void apps_track_survey(void (*log)(const char *line), const char *only) {
    char dir[PATH_CAP], sum_path[PATH_CAP], line[300];
    unsigned char *done;
    int i, r, n = 0;
    uint64_t t0 = thread_now_us();
    if (!g_cat || g_cat->track_count <= 0) {
        log("tracksurvey: no catalog");
        return;
    }
    done = calloc((size_t)g_cat->track_count, 1);
    if (!done) {
        log("tracksurvey: no memory");
        return;
    }
    snprintf(dir, sizeof(dir), "%s/tracksurvey", plat_port_dir());
    plat_mkdir(dir);
    snprintf(sum_path, sizeof(sum_path), "%s/tracksurvey.txt", plat_port_dir());
    fs_remove(sum_path);
    /* Pass 0: the series of the track's own archive (a mod's series for its tracks); pass 1: any series that takes it;
       then none. */
    for (r = 0; r <= 2 * g_rfms.count; r++) {
        const Rfm *rfm = r < 2 * g_rfms.count ? &g_rfms.items[r % g_rfms.count] : 0;
        char rarc[256] = "";
        if (rfm) modfs_archive_of(rfm->path, rarc, sizeof(rarc));
        if (rfm && r < g_rfms.count && !rarc[0]) continue;
        rfm_set_current(rfm);
        modfs_select(rfm ? rfm->path : "", log, 0);
        if (rfm) content_filter(g_cat, rfm, owned_test, 0);
        for (i = 0; i < g_cat->track_count; i++) {
            const CatalogItem *t = &g_cat->tracks[i];
            int k, seen = !rfm;
            if (done[i]) continue;
            if (rfm && r < g_rfms.count) {
                char tarc[256];
                if (!modfs_archive_of(t->path, tarc, sizeof(tarc)) || strcasecmp(tarc, rarc) != 0) continue;
            }
            for (k = 0; rfm && k < g_cat->visible_track_count && !seen; k++) seen = g_cat->visible_tracks[k] == i;
            if (!seen) continue;
            done[i] = 1;
            if (only && only[0]) {
                /* PART, or PART1+PART2+...: any of them; -PART: none that holds it. */
                char part[64];
                const char *p = only;
                int hit = 0, any = 0, out = 0;
                while (*p) {
                    size_t k2 = 0;
                    while (*p && *p != '+' && k2 + 1 < sizeof(part)) part[k2++] = *p++;
                    part[k2] = 0;
                    if (*p == '+') p++;
                    if (part[0] == '-') out |= part[1] && has_text(t->path, part + 1);
                    else if (part[0]) any = 1, hit |= has_text(t->path, part);
                }
                if ((any && !hit) || out) continue;
            }
            ts_track(log, t, rfm, ++n, dir, sum_path);
        }
    }
    rfm_set_current(current_rfm());
    modfs_select(current_rfm() ? current_rfm()->path : "", log, 0);
    content_filter(g_cat, current_rfm(), owned_test, 0);
    reset_tree();
    free(done);
    snprintf(line, sizeof(line), "tracksurvey done: %d tracks in %s; %u s", n, sum_path, (unsigned)((thread_now_us() - t0) / 1000000u));
    log(line);
}

void apps_set_message(const char *text) {
    str_copy(g_msg, sizeof(g_msg), text ? text : "");
}

int apps_take_request(void) {
    int r = g_request;
    g_request = APPS_REQ_NONE;
    return r;
}

/* matsurvey's file, <port dir>/matsurvey.txt, emptied at the survey's start. */
static int g_survey_fd = -1;

static void survey_write(const char *line) {
    if (g_survey_fd < 0) return;
    plat_write(g_survey_fd, line, strlen(line));
    plat_write(g_survey_fd, "\n", 1);
}

/* The survey's state: one car a call (a frame of the menus, so that the renderer gives back what a car's model held
   before the next one loads). */
static struct {
    int on, at, n, loaded;
    int cars_reason[8], mats_reason[8];
    int cars_below, cars_missing, cars_unread, cars_empty, cars_unbound, cars_registry, cars_clean;
    int mats, mats_below, maps_missing, maps_unread, stages_empty, stages_unbound, registry;
    int cars_flat, cubes_flat;            /* cube stages whose file is a picture, not a cube map */
    int cars_dds, cubes_dds;              /* cube stages whose file is a DDS that is not a cube map (filled) */
    int cars_c2d, cubes_2d;               /* cube stages whose name's texture is 2D (sampled as Direct3D samples it) */
    int cars_fc, flats_cube;              /* 2D stages whose name's texture is a cube */
    int cars_pose, pose_moved, pose_most; /* meshes laid out in their instance's pose; the largest move (mm) */
    char pose_most_car[96];
    int cars_pose_race, pose_moved_race, pose_most_race; /* the same for the race models ("matrace") */
    char pose_most_race_car[96];
    int wheel_none, wheel_on, wheel_off; /* race models: no WHEEL instance, drawn in the cockpit's view, not drawn there */
    char wheel_off_car[96];
    int room_dyn, room_dyn_self, room_other, room_other_self; /* the showroom's car shadow by its word, with own receivers */
    /* "matrain": the race models' rain on the cars (spin_rain_report): the cars and the materials of each cause */
    int rn_made, rn_none_cars, rn_none_mats, rn_mod_cars, rn_mod_mats, rn_unlit_cars, rn_unlit_mats;
    int rn_up_cars, rn_up_parts, rn_glass_cars, rn_glass_parts, rn_glassmod_cars, rn_noglass_cars, rn_open, rn_closed;
    float rn_up_area;
    uint64_t t0;
} g_msv;

/* "matrace" (with matsurvey): each car's race model loaded after its showroom model, for its meshes' poses. */
static int g_msv_race;

void apps_material_survey_race(int on) {
    g_msv_race = on;
}

/* "matrain" (with matsurvey): each race model's rain on the cars (spin_rain_report); 2 ("matrainonly"): that alone,
   the showroom's model not loaded (half the time over a big series). */
static int g_msv_rain, g_msv_rain_only;
/* "matfrom=N" (with matsurvey): the series' accepted cars before the N-th left out (a survey cut short, taken up again) */
static int g_msv_from;

void apps_material_survey_rain(int on) {
    g_msv_rain = on != 0;
    g_msv_rain_only = on == 2;
}

void apps_material_survey_from(int n) {
    g_msv_from = n;
}

int apps_material_survey(void (*log)(const char *line), const char *only) {
    static const char *const k_reason[8] = {"a shader name with no GFX block", "a block the game does not create (ShaderLevel)",
                                            "a mod shader's .VSH or .PSH not found", "a mod shader in assembler not translated",
                                            "a mod shader the compiler refuses", "a port family's program not made",
                                            "drawn without a program", "File=asm / File=hlsl"};
    char line[700], path[PATH_CAP];
    const Rfm *rfm = current_rfm();
    int b;
    if (!g_cat || g_cat->vehicle_count <= 0 || !rfm) {
        log("matsurvey: no catalog or no series");
        return 0;
    }
    if (!g_msv.on) {
        memset(&g_msv, 0, sizeof(g_msv));
        g_msv.on = 1;
        g_msv.t0 = thread_now_us();
        snprintf(path, sizeof(path), "%s/matsurvey.txt", plat_port_dir());
        g_survey_fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
        spin_set_vehicles_dir(rfm->vehicles_dir);
        content_filter(g_cat, rfm, owned_test, 0);
        snprintf(line, sizeof(line), "matsurvey: series %s, each accepted car loaded as the showroom loads it%s%s", rfm->name,
                 only && only[0] ? ", those whose path holds " : "", only && only[0] ? only : "");
        survey_write(line);
    }
    while (g_msv.at < g_cat->vehicle_count) {
        const CatalogItem *v = &g_cat->vehicles[g_msv.at++];
        const char *shown = strstr(v->path, "Vehicles/");
        SpinSurvey sv;
        int ok, clean = 1;
        if (!content_vehicle_accepted(v)) continue;
        if (only && only[0] && !has_any(v->path, only)) continue;
        g_msv.n++;
        if (g_msv.n < g_msv_from) continue;
        snprintf(line, sizeof(line), "matsurvey %d %s:", g_msv.n, shown ? shown + 9 : v->path);
        if (g_msv_rain_only) {
            /* "matrainonly": the race model's rain alone, the showroom's model not loaded */
            memset(&sv, 0, sizeof(sv));
            ok = 1;
            survey_write(line);
        } else {
            spin_survey_begin();
            ok = spin_sync(v->path, 0, 0);
            survey_write(line);
            spin_survey_end(survey_write, shown ? shown + 9 : v->path, &sv);
        }
        g_msv.loaded += ok != 0;
        g_msv.mats += sv.materials;
        g_msv.mats_below += sv.below;
        g_msv.maps_missing += sv.maps_missing;
        g_msv.maps_unread += sv.maps_unread;
        g_msv.stages_empty += sv.stages_empty;
        g_msv.stages_unbound += sv.stages_unbound;
        g_msv.registry += sv.registry;
        for (b = 0; b < 8; b++) {
            g_msv.mats_reason[b] += sv.reason_mats[b];
            g_msv.cars_reason[b] += sv.reason_mats[b] > 0;
            if (sv.reason_mats[b]) clean = 0;
        }
        g_msv.cars_below += sv.below > 0;
        g_msv.cars_missing += sv.maps_missing > 0;
        g_msv.cars_unread += sv.maps_unread > 0;
        g_msv.cars_empty += sv.stages_empty > 0;
        g_msv.cars_unbound += sv.stages_unbound > 0;
        g_msv.cars_registry += sv.registry > 0;
        g_msv.cars_flat += sv.cubes_flat > 0;
        g_msv.cubes_flat += sv.cubes_flat;
        g_msv.cars_dds += sv.cubes_dds > 0;
        g_msv.cubes_dds += sv.cubes_dds;
        g_msv.cars_c2d += sv.cubes_2d > 0;
        g_msv.cubes_2d += sv.cubes_2d;
        g_msv.cars_fc += sv.flats_cube > 0;
        g_msv.flats_cube += sv.flats_cube;
        g_msv.cars_pose += sv.pose_moved > 0;
        g_msv.pose_moved += sv.pose_moved;
        if (sv.pose_most_mm > g_msv.pose_most) {
            g_msv.pose_most = sv.pose_most_mm;
            str_copy(g_msv.pose_most_car, sizeof(g_msv.pose_most_car), shown ? shown + 9 : v->path);
        }
        g_msv.room_dyn += sv.room_word == 1;
        g_msv.room_dyn_self += sv.room_word == 1 && sv.room_self > 0;
        g_msv.room_other += sv.room_word == 2;
        g_msv.room_other_self += sv.room_word == 2 && sv.room_self > 0;
        if (sv.maps_missing || sv.maps_unread || sv.stages_empty || sv.stages_unbound || sv.registry || sv.cubes_flat || !ok) clean = 0;
        g_msv.cars_clean += clean;
        if (g_msv_race) {
            /* Its race model (its Graphics GEN), loaded as the session loads it: the meshes laid out in their instance's
               pose (spin.c gen_poses). */
            char label[PATH_CAP + 16];
            int most = 0, moved;
            snprintf(label, sizeof(label), "%s (race model)", shown ? shown + 9 : v->path);
            spin_rain_survey(g_msv_rain);
            spin_race_model(v->path, 0, 0);
            spin_rain_survey(0);
            if (g_msv_rain) {
                SpinRainSurvey rs;
                spin_rain_report(survey_write, label, &rs);
                if (rs.made) {
                    g_msv.rn_made++;
                    g_msv.rn_none_cars += rs.none_mats > 0;
                    g_msv.rn_none_mats += rs.none_mats;
                    g_msv.rn_mod_cars += rs.over_mod_mats > 0;
                    g_msv.rn_mod_mats += rs.over_mod_mats;
                    g_msv.rn_unlit_cars += rs.over_unlit_mats > 0;
                    g_msv.rn_unlit_mats += rs.over_unlit_mats;
                    g_msv.rn_up_cars += rs.dry_up_parts > 0;
                    g_msv.rn_up_parts += rs.dry_up_parts;
                    g_msv.rn_up_area += rs.dry_up_area;
                    g_msv.rn_glass_cars += rs.glass_parts > rs.glass_water;
                    g_msv.rn_glass_parts += rs.glass_parts - rs.glass_water;
                    g_msv.rn_glassmod_cars += rs.glass_mod > 0;
                    g_msv.rn_noglass_cars += !rs.open && !rs.glass_model;
                    g_msv.rn_open += rs.open;
                    g_msv.rn_closed += !rs.open;
                }
            }
            moved = spin_pose_report(survey_write, label, &most);
            g_msv.cars_pose_race += moved > 0;
            g_msv.pose_moved_race += moved;
            if (moved && most > g_msv.pose_most_race) {
                g_msv.pose_most_race = most;
                str_copy(g_msv.pose_most_race_car, sizeof(g_msv.pose_most_race_car), shown ? shown + 9 : v->path);
            }
            switch (spin_wheel_report(survey_write, label)) {
            case 0: g_msv.wheel_none++; break;
            case 1: g_msv.wheel_on++; break;
            default:
                if (!g_msv.wheel_off++) str_copy(g_msv.wheel_off_car, sizeof(g_msv.wheel_off_car), shown ? shown + 9 : v->path);
                break;
            }
        }
        snprintf(line, sizeof(line),
                 "matsurvey %d %s: %s, %d materials, %d below their level, %d without a program, %d maps not found, %d maps found "
                 "and not read, %d stages without their map, %d stages no sampler reads, %d drawn with an earlier GMT's definition",
                 g_msv.n, shown ? shown + 9 : v->path, ok ? "loaded" : "NOT LOADED", sv.materials, sv.below, sv.basic, sv.maps_missing,
                 sv.maps_unread, sv.stages_empty, sv.stages_unbound, sv.registry);
        survey_write(line);
        return 1;
    }
    snprintf(line, sizeof(line), "matsurvey done: %d cars (%d loaded) of series %s, %d materials, %u s; cars without any of the causes below: %d",
             g_msv.n, g_msv.loaded, rfm->name, g_msv.mats, (unsigned)((thread_now_us() - g_msv.t0) / 1000000u), g_msv.cars_clean);
    survey_write(line);
    log(line);
    for (b = 0; b < 8; b++) {
        snprintf(line, sizeof(line), "matsurvey cause: %s: %d cars, %d materials", k_reason[b], g_msv.cars_reason[b], g_msv.mats_reason[b]);
        survey_write(line);
        log(line);
    }
    snprintf(line, sizeof(line),
             "matsurvey cause: materials drawn below their level: %d cars, %d materials; maps not found: %d cars, %d maps; maps found and "
             "not read: %d cars, %d maps; stages without their map: %d cars, %d stages; stages of a mod program no sampler reads: %d cars, "
             "%d stages; drawn with an earlier GMT's definition: %d cars, %d materials",
             g_msv.cars_below, g_msv.mats_below, g_msv.cars_missing, g_msv.maps_missing, g_msv.cars_unread, g_msv.maps_unread, g_msv.cars_empty,
             g_msv.stages_empty, g_msv.cars_unbound, g_msv.stages_unbound, g_msv.cars_registry, g_msv.registry);
    survey_write(line);
    log(line);
    snprintf(line, sizeof(line),
             "matsurvey cause: cube stages whose file is a picture, not a cube map: %d cars, %d stages; a DDS that is not a cube map "
             "(the game's filled cube): %d cars, %d stages; showroom shadow written DYNAMIC: %d cars (%d with own receiving parts, "
             "which take it); written TRUE / STATIC: %d cars, no shadow on the floor (%d with own receiving parts, which do not take it)",
             g_msv.cars_flat, g_msv.cubes_flat, g_msv.cars_dds, g_msv.cubes_dds, g_msv.room_dyn, g_msv.room_dyn_self, g_msv.room_other,
             g_msv.room_other_self);
    survey_write(line);
    log(line);
    snprintf(line, sizeof(line),
             "matsurvey cause: cube stages whose name's texture a 2D stage made first (sampled as Direct3D samples it): %d cars, %d stages; "
             "2D stages whose name's texture a cube stage made first: %d cars, %d stages; meshes laid out in their instance's pose: %d "
             "cars, %d meshes, the largest move %.3f m (%s)",
             g_msv.cars_c2d, g_msv.cubes_2d, g_msv.cars_fc, g_msv.flats_cube, g_msv.cars_pose, g_msv.pose_moved, g_msv.pose_most / 1000.0f,
             g_msv.pose_most_car);
    survey_write(line);
    log(line);
    if (g_msv_race) {
        snprintf(line, sizeof(line), "matsurvey cause: race models, meshes laid out in their instance's pose: %d cars, %d meshes, the largest move %.3f m (%s)",
                 g_msv.cars_pose_race, g_msv.pose_moved_race, g_msv.pose_most_race / 1000.0f, g_msv.pose_most_race_car);
        survey_write(line);
        log(line);
        snprintf(line, sizeof(line),
                 "matsurvey cause: race models, the steering wheel (WHEEL) drawn in the cockpit's view: %d cars; not drawn there: %d cars "
                 "(the first: %s); no WHEEL instance: %d cars",
                 g_msv.wheel_on, g_msv.wheel_off, g_msv.wheel_off ? g_msv.wheel_off_car : "-", g_msv.wheel_none);
        survey_write(line);
        log(line);
    }
    if (g_msv_rain) {
        snprintf(line, sizeof(line),
                 "matsurvey rain: %d race models with their exposure (%d open cockpits, %d closed); materials without the rain (no "
                 "program, or one that reads none): %d cars, %d materials; the rain drawn over a mod's shader: %d cars, %d materials; "
                 "over the port's unlit programs: %d cars, %d materials; outside parts facing up over the body's middle dry by their "
                 "exposure: %d cars, %d parts, %.2f m2; the cabin's glass without the windscreen's water: %d cars, %d parts; the "
                 "windscreen's water over a mod's shader: %d cars; closed cars without a glass's unwrap: %d",
                 g_msv.rn_made, g_msv.rn_open, g_msv.rn_closed, g_msv.rn_none_cars, g_msv.rn_none_mats, g_msv.rn_mod_cars, g_msv.rn_mod_mats,
                 g_msv.rn_unlit_cars, g_msv.rn_unlit_mats, g_msv.rn_up_cars, g_msv.rn_up_parts, g_msv.rn_up_area, g_msv.rn_glass_cars,
                 g_msv.rn_glass_parts, g_msv.rn_glassmod_cars, g_msv.rn_noglass_cars);
        survey_write(line);
        log(line);
    }
    if (g_survey_fd >= 0) plat_close(g_survey_fd);
    g_survey_fd = -1;
    g_msv.on = 0;
    return 0;
}

/* ---- port tool "partsurvey" (autotest.txt; "partsurvey=PART": only the VEH whose path holds PART) ----
   Each car of the series loaded as the showroom loads it (the showroom picked, ~Showroom, or the series' own), one
   model a call (a frame of the menus), once for each distinct GEN (the VEH's folder and its Graphics= value: the
   liveries of a car share it); what became of its meshes (spin_parts_end) in <port dir>/partsurvey.txt, then for each
   cause the cars and meshes or parts it touches. */
static struct {
    int on, at, n, loaded, clean;
    int cars[13], items[13];
    char (*seen)[PATH_CAP + 96];
    int seen_n, seen_cap;
    uint64_t t0;
} g_psv;

int apps_part_survey(void (*log)(const char *line), const char *only) {
    static const char *const k_cause[13] = {"meshes taken from the showroom's files though the car's window holds them",
                                            "meshes not found", "meshes not read as a GMT", "GEN lines the window had no room for",
                                            "empty meshes or parts", "parts of an instance switched off", "parts of a visibility mask the run has not",
                                            "parts of the cockpit's view only", "blended parts without a texture",
                                            "parts outside their LOD at 5 m, no level of their instance drawn",
                                            "parts outside their LOD at 5 m, another level drawn (the game's LOD)",
                                            "textures read from the window's own file, not the .DDS of the pack's MAS of another folder "
                                            "(that .DDS until 5 December 2026)",
                                            "of them, the cube of a cube stage (the game's filled cube of that 2D .DDS until 5 December 2026: "
                                            "magenta in a DXT3 or DXT5)"};
    char line[700], path[PATH_CAP];
    const Rfm *rfm = current_rfm();
    const char *room;
    int b;
    if (!g_cat || g_cat->vehicle_count <= 0 || !rfm) {
        log("partsurvey: no catalog or no series");
        return 0;
    }
    if (!g_psv.on) {
        free(g_psv.seen);
        memset(&g_psv, 0, sizeof(g_psv));
        g_psv.on = 1;
        g_psv.t0 = thread_now_us();
        snprintf(path, sizeof(path), "%s/partsurvey.txt", plat_port_dir());
        g_survey_fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
        spin_set_vehicles_dir(rfm->vehicles_dir);
        content_filter(g_cat, rfm, owned_test, 0);
        room = settings_string("~Showroom", plat_showroom());
        snprintf(line, sizeof(line), "partsurvey: series %s, each distinct GEN of its accepted cars loaded as the showroom loads it, the showroom %s%s%s",
                 rfm->name, room && room[0] ? room : "of the series", only && only[0] ? "; those whose path holds " : "", only && only[0] ? only : "");
        survey_write(line);
    }
    while (g_psv.at < g_cat->vehicle_count) {
        const CatalogItem *v = &g_cat->vehicles[g_psv.at++];
        const char *shown = strstr(v->path, "Vehicles/");
        const char *gfx = content_field(v, "Graphics");
        const char *slash = strrchr(v->path, '/');
        char key[PATH_CAP + 96];
        SpinPartSurvey ps;
        int ok, k, hit = 0;
        if (!content_vehicle_accepted(v)) continue;
        if (only && only[0] && !has_any(v->path, only)) continue;
        snprintf(key, sizeof(key), "%.*s|%s", slash ? (int)(slash - v->path) : 0, v->path, gfx ? gfx : "");
        for (k = 0; k < g_psv.seen_n && strcasecmp(g_psv.seen[k], key) != 0; k++) {
        }
        if (k < g_psv.seen_n) continue;
        if (g_psv.seen_n >= g_psv.seen_cap) {
            g_psv.seen_cap = g_psv.seen_cap ? g_psv.seen_cap * 2 : 256;
            g_psv.seen = xrealloc(g_psv.seen, (size_t)g_psv.seen_cap * sizeof(g_psv.seen[0]));
        }
        str_copy(g_psv.seen[g_psv.seen_n++], sizeof(g_psv.seen[0]), key);
        g_psv.n++;
        spin_parts_begin();
        ok = spin_sync(v->path, 0, 0);
        snprintf(line, sizeof(line), "partsurvey %d %s (%s): %s", g_psv.n, shown ? shown + 9 : v->path, gfx ? gfx : "-", ok ? "loaded" : "NOT LOADED");
        survey_write(line);
        spin_parts_end(survey_write, shown ? shown + 9 : v->path, &ps);
        g_psv.loaded += ok != 0;
        {
            const int item[13] = {ps.taken, ps.missing, ps.refused, ps.full, ps.empty, ps.off, ps.vis, ps.cockpit, ps.bare, ps.lod_none, ps.lod_other,
                                  ps.tex_kept, ps.tex_cube};
            for (b = 0; b < 13; b++) {
                g_psv.cars[b] += item[b] > 0;
                g_psv.items[b] += item[b];
                /* (the instances switched off, the cockpit's parts and the game's LOD are the game's, not losses; the
                   textures kept are the car's own files, read) */
                if (item[b] && b != 5 && b != 7 && b != 10 && b != 11 && b != 12) hit = 1;
            }
        }
        g_psv.clean += ok && !hit;
        return 1;
    }
    snprintf(line, sizeof(line), "partsurvey done: %d GEN (%d loaded) of series %s, %u s; cars without a loss (the causes below but the "
             "instances off, the cockpit's parts and the game's LOD): %d",
             g_psv.n, g_psv.loaded, rfm->name, (unsigned)((thread_now_us() - g_psv.t0) / 1000000u), g_psv.clean);
    survey_write(line);
    log(line);
    for (b = 0; b < 13; b++) {
        snprintf(line, sizeof(line), "partsurvey cause: %s: %d cars, %d", k_cause[b], g_psv.cars[b], g_psv.items[b]);
        survey_write(line);
        log(line);
    }
    if (g_survey_fd >= 0) plat_close(g_survey_fd);
    g_survey_fd = -1;
    free(g_psv.seen);
    g_psv.seen = 0;
    g_psv.on = 0;
    return 0;
}

static int has_text(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    for (; hay && *hay; hay++) {
        if (strncasecmp(hay, needle, n) == 0) return 1;
    }
    return 0;
}

/* Emulator test only: pick the first visible track whose path or name contains this text. */
int apps_pick_track(const char *name) {
    int i;
    if (!g_cat || !name || !name[0]) return 0;
    for (i = 0; i < g_cat->visible_track_count; i++) {
        const CatalogItem *t = &g_cat->tracks[g_cat->visible_tracks[i]];
        if (has_text(t->path, name) || has_text(t->label, name)) {
            g_cat->track_pick = i;
            return 1;
        }
    }
    return 0;
}

int apps_track_count(void) {
    return g_cat ? g_cat->visible_track_count : 0;
}

const char *apps_track_event(int i) {
    const CatalogItem *t;
    if (!g_cat || i < 0 || i >= g_cat->visible_track_count) return "";
    t = &g_cat->tracks[g_cat->visible_tracks[i]];
    return content_field(t, "EventName")[0] ? content_field(t, "EventName") : t->label;
}

int apps_track_pick(void) {
    return g_cat && g_cat->track_pick >= 0 && g_cat->track_pick < g_cat->visible_track_count ? g_cat->track_pick : -1;
}

int apps_pick_track_at(int i) {
    if (!g_cat || i < 0 || i >= g_cat->visible_track_count) return 0;
    g_cat->track_pick = i;
    return 1;
}

const char *apps_track_path(void) {
    const CatalogItem *track = content_selected_track(g_cat);
    return track ? track->path : "";
}

const char *apps_track_label(void) {
    const CatalogItem *track = content_selected_track(g_cat);
    return track ? track->label : "";
}

const char *apps_vehicle_path(void) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    return car ? car->path : "";
}

/* The multiplayer's Fixed Upgrades for the car loaded now (spec_multijoueur 9.4): a client's from the server's information
   (known before its track loads), a host's (the server about to open from the rules page's LOAD CIRCUIT or the test word
   "mphost", or open) from its own option. 0 offline. */
static int mp_fixed_upgrades(void) {
    if (net_role() == NET_ROLE_CLIENT) {
        const NetServerInfo *si = net_server();
        return si && net_join_state(0, 0) == NET_JOIN_ACCEPTED && si->fixed_upgrades;
    }
    if (net_role() == NET_ROLE_HOST || g_mp_host_pending || net_test_host()) return settings_value("Fixed Upgrades", 0) > 0.5f;
    return 0;
}

int apps_upgrade_levels(const char **types, int *levels, int cap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned;
    int lv[UPG_TYPES], i, n = 0;
    const char *package;
    if (!car) {
        return 0;
    }
    refresh_upgrades();
    owned = career_owned(&g_career, car->path);
    /* The installed levels, or with the server's Fixed Upgrades the class package they score: the game loads a
       multiplayer car from its slot's record, whose code is the ready message's (sub_52C6E0, sub_530560 -> sub_480A90). */
    upgrades_net_levels(&g_upgrades, owned, mp_fixed_upgrades(), lv, &package);
    for (i = 0; i < g_upgrades.type_count && n < cap; i++) {
        types[n] = g_upgrades.types[i].name;
        levels[n] = lv[i];
        n++;
    }
    return n;
}

int apps_net_ready_code(unsigned char *code, char *package, size_t pcap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned;
    int lv[UPG_TYPES], cls;
    const char *name = "";
    memset(code, 0, 8);
    if (package && pcap) package[0] = 0;
    if (!car) return 0;
    refresh_upgrades();
    owned = career_owned(&g_career, car->path);
    /* sub_52C6E0: no owned record, no levels (the code stays zero); else its installed levels packed (sub_585CE0 on the
       owned record), or the class package's. */
    if (!owned) return 0;
    cls = upgrades_net_levels(&g_upgrades, owned, mp_fixed_upgrades(), lv, &name);
    upgrades_code_pack(&g_upgrades, lv, code);
    if (package) str_copy(package, pcap, name);
    return cls >= 0 ? 2 : 1;
}

/* Test only: the first visible car owned (1) or not (0) becomes the menu's car. */
void apps_test_pick(int owned) {
    int i;
    for (i = 0; g_cat && i < g_cat->visible_count; i++) {
        const CatalogItem *c = &g_cat->vehicles[g_cat->visible[i]];
        if ((career_owned(&g_career, c->path) != 0) == owned && content_select_vehicle(g_cat, c->path)) {
            open_ancestors(g_cat->row_pick);
            remember_vehicle();
            return;
        }
    }
}

int apps_test_upgrade_pick(const char *type, int level) {
    int t;
    char want[64], *p;
    str_copy(want, sizeof(want), type ? type : "");
    for (p = want; *p; p++) {
        if (*p == '_') *p = ' ';
    }
    refresh_upgrades();
    up_prev_sync(content_selected_vehicle(g_cat), 0);
    if (strcasecmp(want, "CLASS PACKAGES") == 0) {
        /* A class package, by its index: the folder opened at the tree's top, the showroom at its levels. */
        if (!g_upgrades.packages || level < 0 || level >= g_upgrades.class_count) return 0;
        g_up_type = UP_PKG;
        g_up_level = level;
        g_up_pkg_open = 1;
        for (t = 0; t < g_upgrades.type_count && t < UPG_TYPES; t++) g_up_prev[t] = upgrades_class_level(&g_upgrades, level, g_upgrades.types[t].name);
        g_scroll[LIST_UPGRADES] = 0;
        g_scroll_u[LIST_UPGRADES] = 0;
        return 1;
    }
    for (t = 0; t < g_upgrades.type_count; t++) {
        int k, row = 0;
        if (strcasecmp(g_upgrades.types[t].name, want) != 0) continue;
        g_up_type = t;
        g_up_level = level;
        g_up_open[t] = 1;
        if (level >= 0 && level < g_upgrades.types[t].level_count) g_up_prev[t] = level;
        /* The tree scrolled to the type's folder. */
        row = g_upgrades.packages ? 1 + (g_up_pkg_open ? g_upgrades.class_count : 0) : 0;
        for (k = 0; k < t; k++) row += 1 + (g_up_open[k] ? g_upgrades.types[k].level_count : 0);
        g_scroll[LIST_UPGRADES] = row;
        g_scroll_u[LIST_UPGRADES] = 0;
        return level >= 0 && level < g_upgrades.types[t].level_count;
    }
    return 0;
}

void apps_test_upgrade_line(char *out, size_t cap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
    const UpgradeType *t;
    char msg[96];
    size_t n;
    int k, ok;
    refresh_upgrades();
    n = (size_t)snprintf(out, cap, " | car %s owned %d | Money=%d", car ? car->stem : "-", owned != 0, g_career.money);
    if (n < cap && g_up_type == UP_PKG && g_up_level >= 0 && g_up_level < g_upgrades.class_count) {
        /* A class package: its price, its tests, then each type: the class's level, the installed one, those owned. */
        int i;
        n += (size_t)snprintf(out + n, cap - n, " MoneySpent=%d | package \"%s\" Price %d | buy %s | sell %s | install %s |", owned ? owned->money_spent : 0,
                              g_upgrades.classes[g_up_level].name, career_package_price(&g_career, deal_for(car), &g_upgrades, g_up_level),
                              career_package_test(&g_career, deal_for(car), &g_upgrades, 0, g_up_level) ? "yes" : "no",
                              career_package_test(&g_career, deal_for(car), &g_upgrades, 1, g_up_level) ? "yes" : "no",
                              career_package_test(&g_career, deal_for(car), &g_upgrades, 2, g_up_level) ? "yes" : "no");
        for (i = 0; i < g_upgrades.type_count && n < cap; i++) {
            const UpgradeType *ty = &g_upgrades.types[i];
            n += (size_t)snprintf(out + n, cap - n, " %s %d/%d", ty->name, upgrades_class_level(&g_upgrades, g_up_level, ty->name), career_level_installed(owned, ty->name));
            for (k = 0; k < ty->level_count && n < cap; k++) {
                if (k > 0 && career_level_owned(owned, ty->name, k)) n += (size_t)snprintf(out + n, cap - n, "+%d", k);
            }
            if (n < cap) n += (size_t)snprintf(out + n, cap - n, ",");
        }
        return;
    }
    if (n >= cap || g_up_type < 0 || g_up_type >= g_upgrades.type_count) return;
    t = &g_upgrades.types[g_up_type];
    n += (size_t)snprintf(out + n, cap - n, " MoneySpent=%d | %s (Incremental %d, ResaleValue %.2f, %d levels) installed %d owned", owned ? owned->money_spent : 0,
                          t->name, t->incremental, (double)t->resale, t->level_count, career_level_installed(owned, t->name));
    for (k = 0; k < t->level_count && n < cap; k++) {
        if (career_level_owned(owned, t->name, k)) n += (size_t)snprintf(out + n, cap - n, " %d", k);
    }
    if (g_up_level >= 0 && g_up_level < t->level_count && n < cap) {
        n += (size_t)snprintf(out + n, cap - n, " | level %d \"%s\" Price %d", g_up_level, t->levels[g_up_level].name, t->levels[g_up_level].price);
        for (k = 0; k < 3 && n < cap; k++) {
            ok = career_upgrade_test(&g_career, deal_for(car), &g_upgrades, k, g_up_type, g_up_level, msg, sizeof(msg));
            n += (size_t)snprintf(out + n, cap - n, " | %s %s%s%s", k == 0 ? "buy" : k == 1 ? "sell" : "install", ok ? "yes" : "no", msg[0] ? ": " : "", msg);
        }
    }
}

int apps_test_career_reread(char *out, size_t cap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    uint8_t *data = 0;
    size_t size = 0, n = 0;
    char rel[256];
    const char *p;
    int in_car = 0;
    out[0] = 0;
    if (!car || !g_career.path[0] || !read_file(g_career.path, &data, &size)) return 0;
    data = xrealloc(data, size + 1);
    data[size] = 0;
    career_relative_file(&g_career, car->path, rel, sizeof(rel));
    n += (size_t)snprintf(out, cap, "%s:", g_career.path);
    for (p = (const char *)data; *p && n < cap;) {
        char line[512];
        size_t k = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (k + 1 < sizeof(line)) line[k++] = *p;
            p++;
        }
        while (*p == '\r' || *p == '\n') p++;
        line[k] = 0;
        if (strncmp(line, "Money=", 6) == 0 && !in_car) n += (size_t)snprintf(out + n, cap - n, " [CAREER] %s", line);
        if (strcmp(line, "[VEHICLE]") == 0) in_car = 0;
        if (strncmp(line, "File=\"", 6) == 0 && strncasecmp(line + 6, rel, strlen(rel)) == 0) in_car = 1;
        if (!in_car || !line[0]) continue;
        if (strncmp(line, "File=", 5) == 0 || strncmp(line, "MoneySpent=", 11) == 0 || strncmp(line, "UpgradeList:", 12) == 0 || strchr(line, ','))
            n += (size_t)snprintf(out + n, cap - n, " %s", line);
    }
    free(data);
    return 1;
}

/* Test log: the opponents' filter and pool, the season list's states, the season's vehicles, the car and its rights. */
void apps_test_line(char *out, size_t cap) {
    static const char *const st[] = {"in progress", "available", "locked", "funds", "need"};
    const Rfm *rfm = current_rfm();
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
    size_t n;
    int i;
    ensure_classes();
    pool_fill();
    season_states_update();
    season_vehicles_update();
    refresh_upgrades();
    n = (size_t)snprintf(out, cap, " | rfm %s drive %d filter \"%s\" classes %d pool %d | season %d sv %d keep %d states", rfm ? rfm->stem : "-",
                         rfm ? rfm->drive_any_unlocked : -1, g_sp_filter, g_opp_count, g_pool_count, g_season, g_sv_count, g_season_vehicle);
    for (i = 0; rfm && i < rfm->season_count && n < cap; i++) n += (size_t)snprintf(out + n, cap - n, " %s", st[g_season_state[i]]);
    if (n < cap) {
        snprintf(out + n, cap - n, " | car %s owned %d allowed %d class \"%s\" money %d exp %d seasons %d cur %d", car ? car->stem : "-", owned != 0,
                 car ? vehicle_allowed(car) : 0, owned ? upgrades_class(&g_upgrades, owned, car->category) : "", g_career.money, g_career.experience,
                 g_career.season_count, g_career.cur_season);
    }
}

/* ---- the menu themes' model of the widgets (theme_api.c; port choice ~Menu Theme, docs/MODDING_THEMES.md) ----
   What the page's widgets show, as data, read through the functions their drawing and their presses already use
   (spin_texts, slider_get, settings_get, prepare_rows, activate_row, skin_pick): a theme draws them its own way and acts
   on them through the same paths as the OSC page. Nothing here runs while no theme is chosen. */

int apps_widget_class(const char *kind) {
    if (!kind) return APPS_W_OTHER;
    if (list_kind(kind) != LIST_NONE) return APPS_W_LIST;
    if (is_spinner(kind)) return APPS_W_SPINNER;
    if (is_slider(kind)) return APPS_W_SLIDER;
    if (is_check(kind)) return APPS_W_CHECK;
    if (str_eq(kind, "APP_BUTTON_RF_TIMELINE") || str_eq(kind, "APP_BUTTON_RF_TIMELINE_POINTER")) return APPS_W_TIMELINE;
    return APPS_W_OTHER;
}

int apps_widget_value(const Gizmo *g, AppsValue *v) {
    memset(v, 0, sizeof(*v));
    if (!g) return 0;
    v->klass = apps_widget_class(g->kind);
    if (v->klass == APPS_W_SPINNER) {
        spin_texts(g, v->text, sizeof(v->text));
        if (spin_relooked(g->kind)) str_copy(v->text, sizeof(v->text), lang_tr(v->text));
        v->locked = garage_is_spinner(g->kind) && !garage_spin_live(g->kind);
        return 1;
    }
    if (v->klass == APPS_W_SLIDER) {
        SliderState *st = slider_state(g);
        float lo, hi;
        int integer;
        slider_range(g, &lo, &hi, &integer);
        v->share = hi > lo ? (slider_get(g, st) - lo) / (hi - lo) : 0.0f;
        if (v->share < 0.0f) v->share = 0.0f;
        if (v->share > 1.0f) v->share = 1.0f;
        if (garage_is_slider(g->kind)) {
            if (garage_slider_text(g->kind, v->text, sizeof(v->text))) v->share = 0.5f;
        } else {
            const SettingDef *def = settings_find(g->kind);
            if (def) settings_text(def, v->text, sizeof(v->text));
        }
        return 1;
    }
    if (v->klass == APPS_W_CHECK) {
        const SettingDef *def = settings_find(g->kind);
        v->on = def && settings_get(def) > 0.5f;
        v->locked = check_locked(g->kind);
        return 1;
    }
    if (str_eq(g->kind, "APP_TOGGLEAUTOSCROLLCHATBOX") || str_eq(g->kind, "APP_TOGGLERELEVANTSETUPS") || str_eq(g->kind, "APP_TOGGLESHOWONLYOWNED")) {
        v->on = str_eq(g->kind, "APP_TOGGLEAUTOSCROLLCHATBOX") ? g_chat_auto : str_eq(g->kind, "APP_TOGGLERELEVANTSETUPS") ? garage_relevant_only() : g_cat->only_owned;
        return 1;
    }
    return 0;
}

int apps_list_model(const Gizmo *g, int w, int h, void (*row)(void *ctx, const AppsRow *r), void *ctx, int *selected, int *first, int *visible) {
    ListKind kind = list_kind(g ? g->kind : "");
    ListGeom geom;
    int i, sel = -1;
    if (kind == LIST_NONE) return -1;
    list_geom(g, attr_of(g), w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    clamp_scroll(kind, &geom);
    for (i = 0; i < g_row_count; i++) {
        AppsRow r;
        const Row *src = &g_rows[i];
        r.text = ROW_TEXT(src);
        r.depth = src->depth;
        r.type = src->type == ROW_FOLDER ? APPS_ROW_FOLDER : src->type == ROW_LEAF ? APPS_ROW_ITEM : APPS_ROW_TEXT;
        r.open = src->open;
        r.owned = src->owned;
        r.selected = src->selected;
        r.icon = src->icon;
        r.color = src->color;
        if (src->selected && sel < 0) sel = i;
        if (row) row(ctx, &r);
    }
    if (selected) *selected = sel;
    if (first) *first = g_scroll[kind];
    if (visible) *visible = visible_rows(&geom);
    return g_row_count;
}

int apps_list_activate(const Gizmo *g, int w, int h, int index) {
    ListKind kind = list_kind(g ? g->kind : "");
    ListGeom geom;
    if (kind == LIST_NONE) return 0;
    list_geom(g, attr_of(g), w, h, &geom);
    prepare_rows(kind, g, &geom, 0);
    if (index < 0 || index >= g_row_count || g_rows[index].type == ROW_PLAIN) return 0;
    /* As list_click's press on that row (the line under the pointer): the row's action, then the scroll kept in range. */
    activate_row(kind, &g_rows[index]);
    clamp_scroll(kind, &geom);
    return 1;
}

int apps_car_model(AppsCar *c) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const VehicleDeal *deal = deal_for(car);
    const SkinEntry *e = 0;
    int n, i;
    memset(c, 0, sizeof(*c));
    c->skin = -1;
    if (!car) return 0;
    c->label = car->label;
    c->team = car->team;
    c->classes = car->classes;
    c->category = car->category;
    c->path = car->path;
    c->number = content_field(car, "Number");
    c->owned = career_owned(&g_career, car->path) != 0;
    c->state = c->owned ? SHOWROOM_PURCHASED : g_career.experience >= car->unlock_experience ? SHOWROOM_NOT_PURCHASED : SHOWROOM_LOCKED;
    c->price = deal ? deal->base_price : car->base_price;
    c->unlock = car->unlock_experience;
    c->allowed = vehicle_allowed(car);
    n = content_skins(car, &e);
    c->skins = n;
    for (i = 0; i < n; i++) {
        if (strcasecmp(e[i].path, g_skin) == 0) {
            c->skin = i;
            c->skin_label = e[i].label;
            break;
        }
    }
    return 1;
}

int apps_car_skin_step(int dir) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const SkinEntry *e = 0;
    AppsCar c;
    int n = car ? content_skins(car, &e) : 0;
    if (n <= 0 || !apps_car_model(&c)) return 0;
    /* The skin list's line before or after the current one, picked as a press on it picks it (skin_pick). */
    skin_pick(((c.skin < 0 ? 0 : c.skin) + dir % n + n) % n);
    return 1;
}

int apps_car_sheet(PhysSheet *out, char *engine, size_t ecap, char *maker, size_t mcap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    memset(out, 0, sizeof(*out));
    engine[0] = maker[0] = 0;
    if (!car) return 0;
    *out = *car_sheet(car);
    str_copy(engine, ecap, content_field(car, "Engine"));
    str_copy(maker, mcap, content_field(car, "Manufacturer"));
    return out->ok;
}

int apps_car_owned(int *meters, int *spent, int *sell) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
    *meters = *spent = *sell = 0;
    if (!owned) return 0;
    *meters = owned->meters_driven;
    *spent = owned->money_spent;
    refresh_upgrades();
    *sell = career_selling_price(owned, car->base_price, &g_upgrades);
    return 1;
}

const char *apps_car_field(const char *key) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    return car ? content_field(car, key) : "";
}

void apps_track_records(void (*fn)(void *ctx, const char *track, const CareerClassRecord *rec), void *ctx) {
    career_track_stats(&g_career, fn, ctx);
}

int apps_car_upgrades(const char **types, int *levels, int *counts, int cap) {
    const CatalogItem *car = content_selected_vehicle(g_cat);
    const OwnedVehicle *owned = car ? career_owned(&g_career, car->path) : 0;
    int i, n = 0;
    if (!car) return 0;
    refresh_upgrades();
    for (i = 0; i < g_upgrades.type_count && n < cap; i++, n++) {
        types[n] = g_upgrades.types[i].name;
        levels[n] = career_level_installed(owned, g_upgrades.types[i].name);
        counts[n] = g_upgrades.types[i].level_count;
    }
    return n;
}

int apps_career_experience(void) {
    return g_career.experience;
}

const char *apps_player_name(void) {
    return g_player;
}
