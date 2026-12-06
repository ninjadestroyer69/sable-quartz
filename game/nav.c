/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nav.h"

#include "apps.h"
#include "garage.h"
#include "lang.h"

#include <strings.h>

#define NAV_HISTORY 32

typedef struct PageRef {
    int layer, page;
} PageRef;

static Menu *g_menu;
static PageRef g_cur;
static PageRef g_hist[NAV_HISTORY];
static int g_hist_n;
static int g_game_mode = GAME_MODE_NONE;
static int g_credits;
static void (*g_log)(const char *line);

int nav_game_mode(void) {
    return g_game_mode;
}

void nav_set_game_mode(int mode) {
    g_game_mode = mode;
}

void nav_set_log(void (*log)(const char *line)) {
    g_log = log;
}

/* ---- network gizmos ----
   The port hides the classes of the lobby chat (IRC) and of the video export (spec_menus_seance_options 2.2, 2.3, 5.4,
   7.1), the buttons that open a network page, and the other tabs of their tab group. A network page is one holding a
   class of the lobby chat. The quick chat's page (MULTIPLAYER_QUICKCHAT, its six messages of the player file) is not one:
   the game opens it without a network from CONTROLS_MAPPING (spec_pages_osc 5 T9). The session's chat box is shown, as
   the game shows it outside a network (spec_petits_systemes 2.1): its lines (APP_SELBOX_MULTIPLAYERCHAT), its auto-scroll
   toggle and its input box, and its tab (CHAT, a tab of its own page, next to the hidden LOBBY CHAT). */
static int prefix(const char *kind, const char *p) {
    return strncmp(kind, p, strlen(p)) == 0;
}

static int network_page_class(const char *kind) {
    return str_eq(kind, "TEXTINPUT_MULTI_LOBBYCHATINPUT") || str_eq(kind, "APP_UNIQUE_SELBOX_MULTIPLAYER_MONITORCHAT") ||
           str_eq(kind, "APP_UNIQUE_SELBOX_RACEGRID_MONITOR_IRC");
}

static int network_class(const char *kind) {
    return network_page_class(kind) || str_eq(kind, "APP_BUTTON_RF_EXPORT") || str_eq(kind, "APP_RF_FPS_SPINBOX") ||
           str_eq(kind, "APP_RF_RESOULTION_SPINBOX") || str_eq(kind, "APP_RF_QUALITY_SPINBOX");
}

/* A tab of its own page (its single page action opens the page it is on). */
static int own_tab(const Gizmo *g, const char *page) {
    return page && g->action_count == 1 && g->actions[0].type == GIZMO_DO_PAGE && str_eq(g->actions[0].value, page);
}

static int network_page(const char *name) {
    int l, p, i;
    if (!menu_find_page(g_menu, name, &l, &p)) return 0;
    for (i = 0; i < g_menu->layers[l].pages[p].gizmo_count; i++) {
        if (network_page_class(g_menu->layers[l].pages[p].gizmos[i].kind)) return 1;
    }
    return 0;
}

static int opens_network_page(const Gizmo *g) {
    int i;
    for (i = 0; i < g->action_count; i++) {
        if (g->actions[i].type == GIZMO_DO_PAGE && network_page(g->actions[i].value)) return 1;
    }
    return 0;
}

/* The page a network page stands for without its lobby chat (MPLOBBY_MINI_CHAT: MPLOBBY, MONITORPAGEIRC: MONITORPAGE),
   0 none. */
static int plain_page(const char *name, char *out, size_t cap) {
    static const char *const suffix[4] = {"_MINI_CHAT", "_CHAT", " IRC", "IRC"};
    size_t n = strlen(name);
    int k, l, p;
    for (k = 0; k < 4; k++) {
        size_t s = strlen(suffix[k]);
        if (n <= s || n - s >= cap || strcmp(name + n - s, suffix[k]) != 0) continue;
        memcpy(out, name, n - s);
        out[n - s] = 0;
        if (menu_find_page(g_menu, out, &l, &p) && !network_page(out)) return 1;
    }
    return 0;
}

static void mark_network(Gizmo *items, int count, const char *page) {
    int i, j;
    for (i = 0; i < count; i++) {
        items[i].port_hidden = network_class(items[i].kind) || opens_network_page(&items[i]);
        /* The game's rule (sub_4C32E0, spec_langue 1.7): hidden and disabled unless the dictionary's locale is
           "American"; no installed dictionary names one, no installed OSC has the button. */
        if (strcasecmp(items[i].kind, "APP_Button_SeasonPreview") == 0 && !lang_locale_american()) items[i].port_hidden = 1;
    }
    /* A button alone on its row (no tab of a group) that opens a network page is a page's own button, not a lobby
       chat's tab: it opens the page without the chat. JOIN FAILURE PAGE's Back (Do_Page MPLOBBY_MINI_CHAT, the list
       with the IRC lobby's small chat) opens the list, MPLOBBY: until 2 December 2026 it was hidden, and the page could
       not be closed (the user's trial; it has no EnterTarget nor EscTarget). */
    for (i = 0; i < count; i++) {
        int a, alone = 1, moved = 0;
        if (!items[i].port_hidden || network_class(items[i].kind) || !prefix(items[i].kind, "GENERIC_BUTTON")) continue;
        for (j = 0; j < count && alone; j++) {
            if (j != i && prefix(items[j].kind, "GENERIC_BUTTON") && items[j].y == items[i].y && str_eq(items[j].attribute, items[i].attribute))
                alone = 0;
        }
        if (!alone) continue;
        for (a = 0; a < items[i].action_count; a++) {
            char plain[MENU_NAME], line[200];
            GizmoAction *act = &items[i].actions[a];
            if (act->type != GIZMO_DO_PAGE || !network_page(act->value) || !plain_page(act->value, plain, sizeof(plain))) continue;
            snprintf(line, sizeof(line), "nav: %s's button opens %s in place of %s (its lobby chat)", page ? page : "a layer", plain, act->value);
            if (g_log) g_log(line);
            str_copy(act->value, sizeof(act->value), plain);
            moved = 1;
        }
        if (moved && !opens_network_page(&items[i])) items[i].port_hidden = 0;
    }
    /* Tab group: the generic buttons on the same row with the same attribute set as a hidden one, but a tab of its own page
       (the chat box's CHAT, shown with its box). */
    for (i = 0; i < count; i++) {
        if (!items[i].port_hidden || !prefix(items[i].kind, "GENERIC_BUTTON")) continue;
        for (j = 0; j < count; j++) {
            if (j != i && prefix(items[j].kind, "GENERIC_BUTTON") && items[j].y == items[i].y &&
                str_eq(items[j].attribute, items[i].attribute) && !own_tab(&items[j], page)) {
                items[j].port_hidden = 1;
            }
        }
    }
}

/* ---- pages ---- */

void nav_init(Menu *menu, const char *start_page) {
    int l, p;
    g_menu = menu;
    g_hist_n = 0;
    g_cur.layer = g_cur.page = 0;
    if (menu_find_page(menu, start_page, &l, &p)) {
        g_cur.layer = l;
        g_cur.page = p;
    }
    for (l = 0; l < menu->layer_count; l++) {
        mark_network(menu->layers[l].gizmos, menu->layers[l].gizmo_count, 0);
        for (p = 0; p < menu->layers[l].page_count; p++) {
            mark_network(menu->layers[l].pages[p].gizmos, menu->layers[l].pages[p].gizmo_count, menu->layers[l].pages[p].name);
        }
    }
}

Menu *nav_menu(void) {
    return g_menu;
}

int nav_layer_index(void) {
    return g_cur.layer;
}

int nav_page_index(void) {
    return g_cur.page;
}

Layer *nav_layer(void) {
    return g_menu ? &g_menu->layers[g_cur.layer] : 0;
}

Page *nav_page(void) {
    Layer *layer = nav_layer();
    return layer && g_cur.page < layer->page_count ? &layer->pages[g_cur.page] : 0;
}

int nav_open(const char *name) {
    PageRef to;
    int i;
    if (!g_menu || !name || !menu_find_page(g_menu, name, &to.layer, &to.page)) {
        if (g_log && name && name[0]) {
            char line[128];
            snprintf(line, sizeof(line), "nav: no page \"%s\"", name);
            g_log(line);
        }
        return 0;
    }
    if (to.layer == g_cur.layer && to.page == g_cur.page) return 1;
    for (i = g_hist_n - 1; i >= 0; i--) {
        if (g_hist[i].layer == to.layer && g_hist[i].page == to.page) {
            g_hist_n = i;
            g_cur = to;
            return 1;
        }
    }
    if (g_hist_n == NAV_HISTORY) {
        memmove(g_hist, g_hist + 1, sizeof(g_hist[0]) * (NAV_HISTORY - 1));
        g_hist_n--;
    }
    g_hist[g_hist_n++] = g_cur;
    g_cur = to;
    return 1;
}

int nav_back(int count) {
    int done = 0;
    while (count-- > 0 && g_hist_n > 0) {
        g_cur = g_hist[--g_hist_n];
        done++;
    }
    return done;
}

void nav_root(void) {
    g_hist_n = 0;
}

int nav_depth(void) {
    return g_hist_n;
}

int nav_is(const char *name) {
    const Page *page = nav_page();
    return page && name && str_eq(page->name, name);
}

const Page *nav_under(Layer **layer) {
    const Page *page = nav_page();
    int i;
    if (!page || !page->modal) return 0;
    for (i = g_hist_n - 1; i >= 0; i--) {
        Layer *l = &g_menu->layers[g_hist[i].layer];
        const Page *p = &l->pages[g_hist[i].page];
        if (!p->modal) {
            if (layer) *layer = l;
            return p;
        }
    }
    return 0;
}

/* ---- widget states ---- */

int nav_widget_state(const Gizmo *g) {
    if (g->port_hidden) return WIDGET_HIDDEN;
    if (!garage_visible(g->kind)) return WIDGET_HIDDEN;
    return apps_widget_state(g);
}

int nav_credits_toggles(void) {
    return g_credits;
}

void nav_toggle_credits(void) {
    g_credits++;
}
