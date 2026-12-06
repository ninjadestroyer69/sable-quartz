/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Menu themes: the theme's life (its folder, theme.ini, its Lua state in a sandbox, its limits), its calls and its
   failure (theme.h; docs/MODDING_THEMES.md; manual "Menu themes (port choice)"). Its interface is theme_api.c. */
#include "theme_int.h"

#include "apps.h"
#include "common.h"
#include "display.h"
#include "fsutil.h"
#include "glview.h"
#include "lang.h"
#include "loadbar.h"
#include "nav.h"
#include "plat.h"
#include "port.h"
#include "race.h"
#include "replay.h"
#include "settings.h"
#include "textinput.h"
#include "themefont.h"
#include "uikeys.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

ThemeState g_theme;

/* The limits (docs/MODDING_THEMES.md, "Limits"): the memory the theme's Lua state may hold, and the time one of its
   calls may take before it is stopped (a script that loops never freezes the game). The first run of its scripts gets
   longer: it may read its files and build its tables. */
#define THEME_MEM_PC (96u << 20)
#define THEME_MEM_VITA (24u << 20)
#define THEME_CALL_US 250000u
#define THEME_LOAD_US 3000000u

/* Test words (theme_test_words): a theme made to fail; a theme chosen for the run ("theme=NAME"). */
static int g_fail_test; /* 1 an error in on_frame, 2 a loop, 3 memory */
/* "themelangat=N:FILE": at the theme's frame N the game's dictionary becomes that file of the game's folder (as a series
   that loads another one): the theme's texts and on_language follow. */
static int g_lang_at;
static char g_lang_to[160];
static char g_root[512];
static char g_test_theme[THEME_NAME];

void theme_logf(const char *fmt, ...) {
    char line[700];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (g_theme.log) g_theme.log(line);
}

int theme_path(const char *rel, char *out, size_t cap) {
    const char *p;
    if (!rel || !rel[0] || rel[0] == '/' || rel[0] == '\\' || strchr(rel, ':')) return 0;
    for (p = rel; *p; p++) {
        if (p[0] == '.' && p[1] == '.' && (p == rel || p[-1] == '/' || p[-1] == '\\')) return 0;
    }
    snprintf(out, cap, "%s/%s", g_theme.dir, rel);
    return 1;
}

/* ---- the sandbox's limits ---- */

static void *theme_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    (void)ud;
    if (!ptr) osize = 0;
    if (nsize == 0) {
        free(ptr);
        g_theme.mem_used -= osize;
        return 0;
    }
    if (nsize > osize && g_theme.mem_limit && g_theme.mem_used - osize + nsize > g_theme.mem_limit) return 0;
    {
        void *q = realloc(ptr, nsize);
        if (!q) return 0;
        g_theme.mem_used = g_theme.mem_used - osize + nsize;
        if (g_theme.mem_used > g_theme.mem_peak) g_theme.mem_peak = g_theme.mem_used;
        return q;
    }
}

/* Every 1000 instructions: past the call's time, an error (the script stops there, the theme fails). */
static void theme_hook(lua_State *L, lua_Debug *ar) {
    (void)ar;
    if (g_theme.call_start && thread_now_us() - g_theme.call_start > g_theme.call_limit) {
        g_theme.timed_out = 1;
        luaL_error(L, "the theme's call took more than %d ms (a loop?)", (int)(g_theme.call_limit / 1000u));
    }
}

static int msg_handler(lua_State *L) {
    const char *msg = lua_tostring(L, 1);
    if (!msg) msg = luaL_typename(L, 1);
    luaL_traceback(L, L, msg, 1);
    return 1;
}

int theme_call(int nargs, int nresults, const char *what) {
    lua_State *L = g_theme.L;
    int base, rc;
    uint64_t t0;
    if (!L) return 0;
    base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, msg_handler);
    lua_insert(L, base);
    t0 = thread_now_us();
    if (g_theme.call_depth++ == 0) {
        g_theme.call_start = t0;
        g_theme.call_limit = g_theme.frames ? THEME_CALL_US : THEME_LOAD_US;
    }
    rc = lua_pcall(L, nargs, nresults, base);
    if (--g_theme.call_depth == 0) {
        uint64_t us = thread_now_us() - t0;
        g_theme.call_start = 0;
        g_theme.frame_us += us;
    }
    lua_remove(L, base);
    if (!g_theme.active && !g_theme.call_depth && g_theme.L && rc == LUA_OK) {
        /* Stopped during the call (an action of the theme that failed it): the state is closed now. */
        lua_close(L);
        g_theme.L = 0;
        theme_api_close();
        return 0;
    }
    if (rc != LUA_OK) {
        char why[600];
        const char *msg = lua_tostring(L, -1);
        /* The first line of the message (file:line: what), the traceback's lines to the log. */
        snprintf(why, sizeof(why), "%s: %s", what, msg ? msg : "error");
        lua_pop(L, 1);
        if (rc == LUA_ERRMEM) snprintf(why, sizeof(why), "%s: out of its memory (%u KiB at most)", what, (unsigned)(g_theme.mem_limit >> 10));
        theme_fail(why);
        return 0;
    }
    return 1;
}

/* A global function of the theme, pushed; 0 (nothing pushed) when it has none. */
static int theme_fn(const char *name) {
    if (!g_theme.L) return 0;
    if (lua_getglobal(g_theme.L, name) == LUA_TFUNCTION) return 1;
    lua_pop(g_theme.L, 1);
    return 0;
}

static int g_loading_on;

void theme_fail(const char *why) {
    char msg[160], first[400];
    const char *nl;
    if (!g_theme.active && !g_theme.L) return;
    /* The whole message with its traceback in log.txt, line by line: the first says the file and the line. */
    {
        const char *p = why;
        int k = 0;
        while (p && *p && k < 24) {
            nl = strchr(p, '\n');
            snprintf(first, sizeof(first), "%.*s", (int)(nl ? (size_t)(nl - p) : strlen(p)), p);
            if (k == 0) theme_logf("theme: \"%s\" stopped: %s; the game's menus are back for this run", g_theme.name, first);
            else theme_logf("theme:   %s", first);
            k++;
            p = nl ? nl + 1 : 0;
        }
    }
    /* The screen's message: the first line, cut to the message line of the menus. */
    nl = strchr(why, '\n');
    snprintf(msg, sizeof(msg), "Menu theme %s stopped: %.*s", g_theme.name, (int)(nl ? (size_t)(nl - why) : strlen(why)), why);
    apps_set_message(msg);
    g_theme.active = 0;
    loadbar_set_theme(0);
    display_cursor_show(1);
    if (g_theme.L && !g_theme.call_depth) {
        lua_close(g_theme.L);
        g_theme.L = 0;
        theme_api_close();
    }
}

/* ---- theme.ini ---- */

/* The value of key in the ini's text ("" none): the first line "key=value" of its [Theme] section, case ignored. */
static int ini_value(const char *text, const char *key, char *out, size_t cap) {
    const char *p = text;
    int in_theme = 0;
    size_t kl = strlen(key);
    out[0] = 0;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[600];
        char *s, *eq;
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        s = str_trim(line);
        if (s[0] == '[') {
            in_theme = strncasecmp(s, "[Theme]", 7) == 0;
        } else if (in_theme && s[0] && s[0] != ';' && s[0] != '#' && (eq = strchr(s, '=')) != 0) {
            *eq = 0;
            if (strlen(str_trim(s)) == kl && strcasecmp(str_trim(s), key) == 0) {
                str_copy(out, cap, str_trim(eq + 1));
                return 1;
            }
        }
        p = e ? e + 1 : 0;
    }
    return 0;
}

/* Every line of the key in [Theme] (CarView may take several), ", " between, into out: 1, or 0 when they do not fit in
   cap (a line longer than the reader's line, the whole over cap - 1). */
static int ini_values_joined(const char *text, const char *key, char *out, size_t cap) {
    const char *p = text;
    int in_theme = 0;
    size_t kl = strlen(key), len = 0;
    out[0] = 0;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[THEME_CARVIEW + 64];
        char *s, *eq;
        if (n >= sizeof(line)) {
            /* a line the reader cannot hold: refused when it is the key's */
            memcpy(line, p, sizeof(line) - 1);
            line[sizeof(line) - 1] = 0;
            s = str_trim(line);
            if (in_theme && strncasecmp(s, key, kl) == 0 && (s[kl] == '=' || s[kl] == ' ' || s[kl] == '\t')) return 0;
            p = e ? e + 1 : 0;
            continue;
        }
        memcpy(line, p, n);
        line[n] = 0;
        s = str_trim(line);
        if (s[0] == '[') {
            in_theme = strncasecmp(s, "[Theme]", 7) == 0;
        } else if (in_theme && s[0] && s[0] != ';' && s[0] != '#' && (eq = strchr(s, '=')) != 0) {
            *eq = 0;
            if (strlen(str_trim(s)) == kl && strcasecmp(str_trim(s), key) == 0) {
                const char *v = str_trim(eq + 1);
                size_t vl = strlen(v);
                if (len + (len ? 2 : 0) + vl + 1 > cap) return 0;
                if (len) memcpy(out + len, ", ", 2), len += 2;
                memcpy(out + len, v, vl + 1);
                len += vl;
            }
        }
        p = e ? e + 1 : 0;
    }
    return 1;
}

/* The pages theme.ini's CarView names: each one a page of the menu that chooses the car (a showroom or a list of the
   vehicles), the 3D car shown there (docs/MODDING_THEMES.md, "The 3D car"). */
static int car_pages_ok(const char *list, char *why, size_t cap) {
    Menu *menu = nav_menu();
    char buf[THEME_CARVIEW], *tok, *save = 0;
    int n = 0;
    str_copy(buf, sizeof(buf), list);
    for (tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(0, ",", &save)) {
        int li, pi, k, ok = 0;
        const Page *pg;
        tok = str_trim(tok);
        if (!tok[0]) continue;
        if (!menu || !menu_find_page(menu, tok, &li, &pi)) {
            snprintf(why, cap, "theme.ini's CarView names \"%s\", which is no page of the menus", tok);
            return 0;
        }
        pg = &menu->layers[li].pages[pi];
        for (k = 0; k < pg->gizmo_count && !ok; k++) {
            const char *kind = pg->gizmos[k].kind;
            ok = str_eq(kind, "APP_PICTURE_VEHICLEDISPLAY") || str_eq(kind, "APP_PICTURE_MAINPAGEVEHICLEDISPLAY") ||
                 strstr(kind, "VEHICLETREELIST") || strstr(kind, "VEHICLEFILELIST") || str_eq(kind, "APP_SELBOX_VEHICLELIST");
        }
        if (!ok) {
            snprintf(why, cap, "theme.ini's CarView names \"%s\", a page that does not choose the car", tok);
            return 0;
        }
        n++;
    }
    if (!n) snprintf(why, cap, "theme.ini has no CarView: a theme shows the 3D car on its choice of the car");
    return n > 0;
}

/* ---- the sandbox ---- */

/* load(chunk [, name [, mode [, env]]]): text only (the base library's load refuses nothing). */
static int sb_load(lua_State *L) {
    size_t len;
    const char *s = luaL_checklstring(L, 1, &len);
    const char *name = luaL_optstring(L, 2, "=(load)");
    int env = !lua_isnone(L, 4);
    if (len && s[0] == LUA_SIGNATURE[0]) {
        luaL_pushfail(L);
        lua_pushliteral(L, "binary chunks are not loaded by a theme");
        return 2;
    }
    if (luaL_loadbufferx(L, s, len, name, "t") != LUA_OK) {
        luaL_pushfail(L);
        lua_insert(L, -2);
        return 2;
    }
    if (env) {
        lua_pushvalue(L, 4);
        if (!lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
    }
    return 1;
}

/* print(...): to log.txt, "theme: " first. */
static int sb_print(lua_State *L) {
    char line[600];
    size_t n = 0;
    int i, top = lua_gettop(L);
    line[0] = 0;
    for (i = 1; i <= top && n < sizeof(line) - 1; i++) {
        const char *s = luaL_tolstring(L, i, 0);
        n += (size_t)snprintf(line + n, sizeof(line) - n, "%s%s", i > 1 ? "\t" : "", s);
        lua_pop(L, 1);
    }
    theme_logf("theme: %s: %s", g_theme.name, line);
    return 0;
}

/* require(name): name.lua of the theme's folder (dots are folders), run once, its value kept. */
static int sb_require(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char rel[256], path[600];
    uint8_t *data = 0;
    size_t size = 0, i;
    lua_getfield(L, LUA_REGISTRYINDEX, "theme.loaded");
    if (lua_getfield(L, -1, name) != LUA_TNIL) return 1;
    lua_pop(L, 1);
    snprintf(rel, sizeof(rel), "%s.lua", name);
    for (i = 0; rel[i] && i + 4 < strlen(rel); i++) {
        if (rel[i] == '.') rel[i] = '/';
    }
    if (!theme_path(rel, path, sizeof(path)) || !read_file(path, &data, &size)) return luaL_error(L, "module '%s' not found (%s)", name, rel);
    {
        char chunk[300];
        int rc;
        snprintf(chunk, sizeof(chunk), "@%s", rel);
        rc = luaL_loadbufferx(L, (const char *)data, size, chunk, "t");
        free(data);
        if (rc != LUA_OK) return lua_error(L);
    }
    lua_pushstring(L, name);
    lua_call(L, 1, 1);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, name);
    return 1;
}

/* collectgarbage: the counting and collecting options only (the others would change the theme's limits). */
static int sb_collect(lua_State *L) {
    const char *opt = luaL_optstring(L, 1, "collect");
    if (strcmp(opt, "count") == 0) {
        lua_pushnumber(L, (lua_Number)lua_gc(L, LUA_GCCOUNT, 0) + (lua_Number)lua_gc(L, LUA_GCCOUNTB, 0) / 1024.0);
        return 1;
    }
    if (strcmp(opt, "step") == 0) {
        lua_pushboolean(L, lua_gc(L, LUA_GCSTEP, (int)luaL_optinteger(L, 2, 0)));
        return 1;
    }
    lua_gc(L, LUA_GCCOLLECT);
    lua_pushinteger(L, 0);
    return 1;
}

static void sandbox_open(lua_State *L) {
    static const char *const drop[] = {"dofile", "loadfile", "load", "print", "collectgarbage", "require"};
    size_t i;
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 5);
    for (i = 0; i < sizeof(drop) / sizeof(drop[0]); i++) {
        lua_pushnil(L);
        lua_setglobal(L, drop[i]);
    }
    /* string.dump writes binary chunks: nothing loads them here. */
    lua_getglobal(L, "string");
    lua_pushnil(L);
    lua_setfield(L, -2, "dump");
    lua_pop(L, 1);
    lua_pushcfunction(L, sb_load);
    lua_setglobal(L, "load");
    lua_pushcfunction(L, sb_print);
    lua_setglobal(L, "print");
    lua_pushcfunction(L, sb_collect);
    lua_setglobal(L, "collectgarbage");
    lua_pushcfunction(L, sb_require);
    lua_setglobal(L, "require");
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "theme.loaded");
}

/* ---- start ---- */

static int theme_loading_draw(float fraction);

void theme_start(const char *game_root, const ThemeHost *host, void (*log)(const char *line)) {
    char ini_path[600], main_rel[128], main_path[600], why[300], api[16];
    int carview_ok = 1;
    uint8_t *data = 0;
    size_t size = 0;
    const char *name;
    memset(&g_theme, 0, sizeof(g_theme));
    str_copy(g_root, sizeof(g_root), game_root ? game_root : "");
    g_theme.log = log;
    g_theme.host = host;
    if (!port_on(PORT_MENU_THEME) && !g_test_theme[0]) return;
    name = g_test_theme[0] ? g_test_theme : settings_string("~Menu Theme Name", plat_menu_theme());
    if (port_on(PORT_MOD_MENUS)) {
        theme_logf("theme: ~Mod Menus 1 comes first: the series' menus, no theme");
        return;
    }
    if (!name || !name[0]) {
        theme_logf("theme: ~Menu Theme 1 but no theme named (rfpc.ini's MenuTheme): the game's menus");
        return;
    }
    str_copy(g_theme.name, sizeof(g_theme.name), name);
    snprintf(g_theme.dir, sizeof(g_theme.dir), "%s/%s", plat_themes_dir(), name);
    if (strchr(name, '/') || strchr(name, '\\') || strstr(name, "..")) {
        snprintf(why, sizeof(why), "theme: \"%s\" is no folder name: the game's menus", name);
        theme_logf("%s", why);
        return;
    }
    snprintf(ini_path, sizeof(ini_path), "%s/theme.ini", g_theme.dir);
    if (!read_file(ini_path, &data, &size)) {
        theme_logf("theme: \"%s\" not found (%s): the game's menus", name, ini_path);
        apps_set_message("Menu theme not found: the game's menus");
        return;
    }
    {
        char *text = (char *)realloc(data, size + 1);
        if (!text) {
            free(data);
            return;
        }
        text[size] = 0;
        ini_value(text, "Name", g_theme.title, sizeof(g_theme.title));
        ini_value(text, "Api", api, sizeof(api));
        if (!ini_value(text, "Main", main_rel, sizeof(main_rel))) str_copy(main_rel, sizeof(main_rel), "main.lua");
        carview_ok = ini_values_joined(text, "CarView", g_theme.car_pages, sizeof(g_theme.car_pages));
        free(text);
    }
    if (!carview_ok) {
        theme_logf("theme: \"%s\" refused: theme.ini's CarView lines are over %d characters in all; the game's menus", name, THEME_CARVIEW - 1);
        apps_set_message("Menu theme refused (its CarView is too long): the game's menus");
        g_theme.car_pages[0] = 0;
        return;
    }
    if (atoi(api) < 1 || atoi(api) > THEME_API_VERSION) {
        theme_logf("theme: \"%s\" asks for the themes' interface %s, this program has 1 to %d (theme.ini's Api): refused, the game's menus", name,
                   api[0] ? api : "(none)", THEME_API_VERSION);
        apps_set_message("Menu theme refused (its Api): the game's menus");
        return;
    }
    if (!car_pages_ok(g_theme.car_pages, why, sizeof(why))) {
        theme_logf("theme: \"%s\" refused: %s; the game's menus", name, why);
        apps_set_message("Menu theme refused (no 3D car on its car choice): the game's menus");
        return;
    }
    g_theme.mem_limit = plat_id() == PLAT_VITA ? THEME_MEM_VITA : THEME_MEM_PC;
    g_theme.L = lua_newstate(theme_alloc, 0);
    if (!g_theme.L) {
        theme_logf("theme: \"%s\": no Lua state: the game's menus", name);
        return;
    }
    lua_sethook(g_theme.L, theme_hook, LUA_MASKCOUNT, 1000);
    sandbox_open(g_theme.L);
    theme_api_open(g_theme.L);
    g_theme.active = 1;
    g_theme.sw = (int)display_screen_w();
    g_theme.sh = (int)display_screen_h();
    str_copy(g_theme.lang_file, sizeof(g_theme.lang_file), lang_file());
    theme_api_language();
    /* main.lua run once (its functions defined), then on_load. */
    if (!theme_path(main_rel, main_path, sizeof(main_path)) || !read_file(main_path, &data, &size)) {
        theme_fail("theme.ini's Main (main.lua) not found");
        return;
    }
    {
        char chunk[160];
        int rc;
        snprintf(chunk, sizeof(chunk), "@%s", main_rel);
        rc = luaL_loadbufferx(g_theme.L, (const char *)data, size, chunk, "t");
        free(data);
        if (rc != LUA_OK) {
            char msg[600];
            snprintf(msg, sizeof(msg), "%s", lua_tostring(g_theme.L, -1));
            theme_fail(msg);
            return;
        }
    }
    if (!theme_call(0, 0, main_rel)) return;
    if (theme_fn("on_load") && !theme_call(0, 0, "on_load")) return;
    if (theme_fn("on_resize")) {
        theme_api_push_screen(g_theme.L);
        if (!theme_call(1, 0, "on_resize")) return;
    }
    loadbar_set_theme(theme_loading_draw);
    theme_logf("theme: \"%s\" (%s) draws the menus (%s), its Lua state %u KiB of %u KiB, its start %.1f ms", name,
               g_theme.title[0] ? g_theme.title : name, g_theme.dir, (unsigned)(g_theme.mem_used >> 10), (unsigned)(g_theme.mem_limit >> 10),
               (double)g_theme.frame_us / 1000.0);
    g_theme.frame_us = 0;
}

int theme_active(void) {
    return g_theme.active;
}

void theme_shutdown(void) {
    if (g_theme.L) {
        lua_close(g_theme.L);
        g_theme.L = 0;
        theme_api_close();
    }
    g_theme.active = 0;
    loadbar_set_theme(0);
    themefont_reset();
}

/* ---- input ---- */

static const char *key_name(unsigned code) {
    static const struct {
        unsigned short dik;
        const char *name;
    } k[] = {
        {0x01, "escape"}, {0x1C, "enter"}, {0x9C, "enter"}, {0x0F, "tab"}, {0x0E, "backspace"}, {0x39, "space"}, {0xC8, "up"},
        {0xD0, "down"}, {0xCB, "left"}, {0xCD, "right"}, {0xC9, "pageup"}, {0xD1, "pagedown"}, {0xC7, "home"}, {0xCF, "end"},
        {0xD3, "delete"}, {0xD2, "insert"}, {0x3B, "f1"}, {0x3C, "f2"}, {0x3D, "f3"}, {0x3E, "f4"}, {0x3F, "f5"}, {0x40, "f6"},
        {0x41, "f7"}, {0x42, "f8"}, {0x43, "f9"}, {0x44, "f10"}, {0x57, "f11"}, {0x58, "f12"},
    };
    size_t i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (k[i].dik == code) return k[i].name;
    }
    return 0;
}

static const char *pad_name(unsigned bit) {
    switch (bit) {
    case PLAT_BTN_UP: return "up";
    case PLAT_BTN_DOWN: return "down";
    case PLAT_BTN_LEFT: return "left";
    case PLAT_BTN_RIGHT: return "right";
    case PLAT_BTN_CROSS: return "cross";
    case PLAT_BTN_CIRCLE: return "circle";
    case PLAT_BTN_SQUARE: return "square";
    case PLAT_BTN_TRIANGLE: return "triangle";
    case PLAT_BTN_START: return "start";
    case PLAT_BTN_SELECT: return "select";
    case PLAT_BTN_L1: return "l1";
    case PLAT_BTN_R1: return "r1";
    case PLAT_BTN_LTRIGGER: return "l2";
    case PLAT_BTN_RTRIGGER: return "r2";
    default: return 0;
    }
}

/* One event to on_input: 1 when the theme took it (it returned true). */
static int send_event(const char *type, const char *field, const char *value, int x, int y, int n, int ch) {
    lua_State *L = g_theme.L;
    int took = 0;
    if (!g_theme.active || !theme_fn("on_input")) return 0;
    lua_createtable(L, 0, 6);
    lua_pushstring(L, type);
    lua_setfield(L, -2, "type");
    if (field && value) {
        lua_pushstring(L, value);
        lua_setfield(L, -2, field);
    }
    lua_pushinteger(L, x);
    lua_setfield(L, -2, "x");
    lua_pushinteger(L, y);
    lua_setfield(L, -2, "y");
    if (n) {
        lua_pushinteger(L, n);
        lua_setfield(L, -2, "dir");
    }
    if (ch) {
        char u[8];
        int len = utf8_put((unsigned)ch, u);
        lua_pushlstring(L, u, (size_t)len);
        lua_setfield(L, -2, "char");
    }
    if (!theme_call(1, 1, "on_input")) return 1;
    took = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return took;
}

#define PAD_DIRS (PLAT_BTN_UP | PLAT_BTN_DOWN | PLAT_BTN_LEFT | PLAT_BTN_RIGHT)

void theme_input(const ThemeInput *in) {
    static int px = -1, py = -1;
    static unsigned held, pad_was;
    static const unsigned mbits[3] = {PLAT_MOUSE_LEFT, PLAT_MOUSE_RIGHT, PLAT_MOUSE_MIDDLE};
    static const char *const mnames[3] = {"left", "right", "middle"};
    static int touch_was;
    /* The pad's cross is the left button at the pointer while it is held, as the game's menus press it with the pad (the
       cursor the stick moves; main.c), unless the theme moved a focus of its own with the d-pad or the arrows since the
       pointer last moved (pad_focus): then the cross is offered to the theme first ("pad", "cross"), and it is the left
       button only when the theme leaves it. */
    static int pad_focus, cross_down;
    const ThemeHost *h = g_theme.host;
    unsigned buttons;
    int i;
    if (!g_theme.active) return;
    if (in->mouse && (in->mx != px || in->my != py)) {
        px = in->mx;
        py = in->my;
        pad_focus = 0;
        send_event("move", 0, 0, px, py, 0, 0);
    }
    if ((in->pad_pressed & PLAT_BTN_CROSS) && g_theme.active && !(pad_focus && send_event("pad", "button", "cross", px, py, 0, 0)))
        cross_down = 1;
    if (!(in->pad_held & PLAT_BTN_CROSS)) cross_down = 0;
    buttons = in->buttons | (cross_down ? (unsigned)PLAT_MOUSE_LEFT : 0u);
    for (i = 0; i < 3 && g_theme.active; i++) {
        unsigned b = mbits[i];
        if ((buttons & b) && !(held & b)) send_event("down", "button", mnames[i], px, py, 0, 0);
        else if (!(buttons & b) && (held & b)) send_event("up", "button", mnames[i], px, py, 0, 0);
    }
    held = buttons;
    /* The wheel the theme leaves, the right stick and (below) L2 / R2: the list under the pointer scrolled, as the game's
       menus scroll the list under their cursor. */
    if (in->wheel && g_theme.active && !send_event("wheel", 0, 0, px, py, in->wheel, 0) && g_theme.active)
        theme_api_scroll_at((float)px, (float)py, -in->wheel);
    if (in->stick_rows && g_theme.active) theme_api_scroll_at((float)px, (float)py, in->stick_rows);
    /* The front screen (the Vita): a finger is the left button where it is. */
    if (in->touch && !touch_was && g_theme.active) {
        px = in->tx, py = in->ty;
        pad_focus = 0;
        send_event("move", 0, 0, px, py, 0, 0);
        send_event("down", "button", "left", px, py, 0, 0);
    } else if (in->touch && g_theme.active && (in->tx != px || in->ty != py)) {
        px = in->tx, py = in->ty;
        pad_focus = 0;
        send_event("move", 0, 0, px, py, 0, 0);
    } else if (!in->touch && touch_was && g_theme.active) {
        send_event("up", "button", "left", px, py, 0, 0);
    }
    touch_was = in->touch;
    for (i = 0; i < in->key_n && g_theme.active && !in->typing; i++) {
        unsigned code = in->keys[i], dik = UIKEY_CODE(code);
        const char *name = key_name(dik);
        int ch = uikeys_char(code);
        char buf[16];
        if (!name) {
            if (ch > 32 && ch < 256) {
                snprintf(buf, sizeof(buf), "char");
                name = buf;
            } else {
                continue;
            }
        }
        if (send_event("key", "key", name, px, py, 0, ch > 31 ? ch : 0)) {
            /* an arrow or Tab the theme took: its own focus moved */
            if (dik == 0xC8 || dik == 0xD0 || dik == 0xCB || dik == 0xCD || dik == 0x0F) pad_focus = 1;
            continue;
        }
        /* The defaults: Enter the page's EnterTarget, Escape its EscTarget or the page before. */
        if (dik == 0x1C || dik == 0x9C) h->key_target(0);
        else if (dik == 0x01 && !h->key_target(1)) h->back();
    }
    for (i = 0; i < 32 && g_theme.active; i++) {
        unsigned bit = 1u << i;
        const char *name;
        if (bit == PLAT_BTN_CROSS || !(in->pad_pressed & bit) || (name = pad_name(bit)) == 0) continue;
        if (send_event("pad", "button", name, px, py, 0, 0)) {
            if (bit & PAD_DIRS) pad_focus = 1;
            continue;
        }
        if (!g_theme.active) break;
        /* The defaults, the game's menus' pad: Circle the page before, Start the EXIT button; up and down the selection of
           the list under the pointer, left and right a step of the spinner or slider under it; L1 / R1 the page's tab
           before or after; L2 / R2 six rows of the list under the pointer. */
        switch (bit) {
        case PLAT_BTN_CIRCLE: h->back(); break;
        case PLAT_BTN_START: h->exit(); break;
        case PLAT_BTN_UP:
        case PLAT_BTN_DOWN: theme_api_move_at((float)px, (float)py, bit == PLAT_BTN_UP ? -1 : 1); break;
        case PLAT_BTN_LEFT:
        case PLAT_BTN_RIGHT: theme_api_adjust_at((float)px, (float)py, bit == PLAT_BTN_LEFT ? -1 : 1, !(pad_was & bit)); break;
        case PLAT_BTN_L1:
        case PLAT_BTN_R1: h->page_tab(bit == PLAT_BTN_L1 ? -1 : 1); break;
        case PLAT_BTN_LTRIGGER:
        case PLAT_BTN_RTRIGGER: theme_api_scroll_at((float)px, (float)py, bit == PLAT_BTN_LTRIGGER ? -6 : 6); break;
        default: break;
        }
    }
    pad_was = in->pad_held;
}

/* ---- "themesizes": the theme's picture at any size, drawn off the screen ----
   "themesizes=1080x1920,3840x2160,..." (with "themesizeat=N", the theme's frame to start at, 120 by default;
   "themesizename=TAG", the pictures' prefix): for each size, one frame of the theme is drawn at that size into a render
   target that stands for the screen (glview_base_target: the 3D views drawn by the frame come back to it), sys.screen()
   giving that size (on_resize first, then on_frame); the target is then shown tile by tile on the screen and read
   back (glview_shot_take), and written as <port folder>/themesizes/TAG_WxH.tga. The theme is laid out again at the
   window's size afterwards. A picture larger than the screen is so never drawn on the player's screen at its size.
   "themesizescreen": the frame before, as the window shows it, written as TAG_screen_WxH.tga (the same page to compare). */
static struct {
    int n, cur, phase, at, tile;
    int w[32], h[32];
    char tag[32];
    GlTarget t;
    uint8_t *img;
    int tile_x, tile_y, tile_w, tile_h;
    int done, quit;
    int screen; /* "themesizescreen": the frame before the first picture, as drawn on the screen, written too */
} g_cap;

static void cap_parse(const char *text) {
    const char *t = strstr(text, "themesizes=");
    const char *one = strstr(text, "themesize="); /* "themesize=WxH,...", the same */
    const char *a = strstr(text, "themesizeat=");
    const char *n = strstr(text, "themesizename=");
    g_cap.at = a ? atoi(a + 12) : 120;
    g_cap.screen = strstr(text, "themesizescreen") != 0;
    str_copy(g_cap.tag, sizeof(g_cap.tag), "theme");
    if (n) {
        size_t k = 0;
        n += 14;
        while (n[k] > ' ' && k + 1 < sizeof(g_cap.tag)) k++;
        memcpy(g_cap.tag, n, k);
        g_cap.tag[k] = 0;
    }
    if (t) t += 11;
    else if (one) t = one + 10;
    else return;
    while (*t > ' ' && g_cap.n < 32) {
        int w = atoi(t), h = 0;
        const char *x = strchr(t, 'x');
        if (x) h = atoi(x + 1);
        if (w >= 64 && h >= 64 && w <= 16384 && h <= 16384) {
            g_cap.w[g_cap.n] = w;
            g_cap.h[g_cap.n] = h;
            g_cap.n++;
        }
        while (*t > ' ' && *t != ',') t++;
        if (*t == ',') t++;
    }
}

int theme_capturing(void) {
    return g_cap.n > 0 && g_cap.cur < g_cap.n;
}

/* The tile read back: its rows (the screen's, from the bottom) into the picture at the tile's place. */
static void cap_take(uint8_t *rgba, int w, int h, void *ctx) {
    int r;
    (void)ctx;
    if (!rgba || !g_cap.img) {
        free(rgba);
        return;
    }
    for (r = 0; r < g_cap.tile_h && r < h; r++) {
        const uint8_t *src = rgba + ((size_t)(h - 1 - r) * (size_t)w) * 4;
        uint8_t *dst = g_cap.img + (((size_t)(g_cap.tile_y + r) * (size_t)g_cap.w[g_cap.cur]) + (size_t)g_cap.tile_x) * 4;
        memcpy(dst, src, (size_t)(g_cap.tile_w < w ? g_cap.tile_w : w) * 4);
    }
    free(rgba);
}

static void cap_write(void) {
    int w = g_cap.w[g_cap.cur], h = g_cap.h[g_cap.cur];
    size_t i, n = (size_t)w * (size_t)h;
    uint8_t *file = (uint8_t *)malloc(n * 4 + 18);
    char path[PATH_CAP];
    if (!file) return;
    memset(file, 0, 18);
    file[2] = 2;
    file[12] = (uint8_t)w, file[13] = (uint8_t)(w >> 8), file[14] = (uint8_t)h, file[15] = (uint8_t)(h >> 8);
    file[16] = 32;
    file[17] = 0x28; /* 8 bits of alpha, rows from the top */
    for (i = 0; i < n; i++) {
        const uint8_t *p = g_cap.img + i * 4;
        uint8_t *q = file + 18 + i * 4;
        q[0] = p[2], q[1] = p[1], q[2] = p[0], q[3] = 255;
    }
    snprintf(path, sizeof(path), "%s/themesizes", plat_port_dir());
    plat_mkdir(path);
    snprintf(path, sizeof(path), "%s/themesizes/%s_%dx%d.tga", plat_port_dir(), g_cap.tag, w, h);
    write_file(path, file, n * 4 + 18);
    free(file);
    theme_logf("themesizes: %s, the theme drawn at %d x %d (%s)", path, w, h, g_theme.screen_kind);
}

/* Before the frame (main.c, before glview_begin): the picture at the next size drawn into its target. */
void theme_offscreen(void) {
    int w, h, real_w, real_h;
    if (g_cap.screen == 1 && theme_capturing() && g_theme.active && g_cap.cur == 0 && g_cap.phase == 0 && g_theme.frames + 1 >= (unsigned)g_cap.at) {
        /* The same page on the screen, for comparison: TAG_screen_WxH.tga, the window's frame just before. */
        char path[PATH_CAP];
        snprintf(path, sizeof(path), "%s/themesizes", plat_port_dir());
        plat_mkdir(path);
        snprintf(path, sizeof(path), "%s/themesizes/%s_screen_%dx%d.tga", plat_port_dir(), g_cap.tag, g_theme.sw, g_theme.sh);
        glview_shot(path);
        theme_logf("themesizes: %s, the theme drawn on the screen", path);
        g_cap.screen = 2;
        return;
    }
    if (!theme_capturing() || !g_theme.active || g_cap.phase != 0 || g_theme.frames < (unsigned)g_cap.at) return;
    w = g_cap.w[g_cap.cur];
    h = g_cap.h[g_cap.cur];
    if (!glview_target_create(&g_cap.t, w, h, 1)) {
        theme_logf("themesizes: no target of %d x %d", w, h);
        g_cap.cur++;
        return;
    }
    real_w = g_theme.sw;
    real_h = g_theme.sh;
    g_cap.img = (uint8_t *)calloc((size_t)w * (size_t)h, 4);
    glview_base_target(&g_cap.t);
    glview_target_bind(&g_cap.t, 0);
    glview_ortho();
    glview_rect(0, 0, (float)w, (float)h, RGBA8(0, 0, 0, 255));
    g_theme.sw = w;
    g_theme.sh = h;
    g_theme.frame++;
    theme_api_frame();
    if (theme_fn("on_resize")) {
        theme_api_push_screen(g_theme.L);
        theme_call(1, 0, "on_resize");
    }
    if (g_theme.active && theme_fn("on_frame")) {
        lua_pushnumber(g_theme.L, 0.0);
        theme_call(1, 0, "on_frame");
    }
    glview_base_target(0);
    glview_target_bind(0, 0);
    glview_ortho();
    g_theme.sw = real_w;
    g_theme.sh = real_h;
    if (g_theme.active && theme_fn("on_resize")) {
        theme_api_push_screen(g_theme.L);
        theme_call(1, 0, "on_resize");
    }
    g_cap.phase = 1;
    g_cap.tile = 0;
}

/* At the frame's end (theme_draw): the next tile of the target over the screen, read back at the swap. */
static void cap_tile(void) {
    int w, h, cols, rows, sw = g_theme.sw, sh = g_theme.sh;
    if (!theme_capturing() || g_cap.phase != 1) return;
    w = g_cap.w[g_cap.cur];
    h = g_cap.h[g_cap.cur];
    cols = (w + sw - 1) / sw;
    rows = (h + sh - 1) / sh;
    if (g_cap.tile > 0) {
        /* the tile of the frame before was read at its swap */
    }
    if (g_cap.tile >= cols * rows) {
        cap_write();
        free(g_cap.img);
        g_cap.img = 0;
        glview_target_free(&g_cap.t);
        memset(&g_cap.t, 0, sizeof(g_cap.t));
        g_cap.phase = 0;
        g_cap.cur++;
        if (!theme_capturing()) theme_logf("themesizes: %d pictures written", g_cap.n);
        return;
    }
    g_cap.tile_x = (g_cap.tile % cols) * sw;
    g_cap.tile_y = (g_cap.tile / cols) * sh;
    g_cap.tile_w = w - g_cap.tile_x < sw ? w - g_cap.tile_x : sw;
    g_cap.tile_h = h - g_cap.tile_y < sh ? h - g_cap.tile_y : sh;
    glview_rect(0, 0, (float)sw, (float)sh, RGBA8(0, 0, 0, 255));
    /* Copied without blending: the target's colours are the frame's (its alpha is only what the theme's last blends left
       there, below 1 under a translucent colour: blended, the tile would come out darker than the screen). */
    glview_flush();
    gfx_blend(0);
    glview_draw_sub(g_cap.t.tex, 0, 0, (float)g_cap.tile_w, (float)g_cap.tile_h, (float)g_cap.tile_x / (float)w, (float)g_cap.tile_y / (float)h,
                    (float)(g_cap.tile_x + g_cap.tile_w) / (float)w, (float)(g_cap.tile_y + g_cap.tile_h) / (float)h, 0xFFFFFFFFu);
    glview_flush();
    gfx_blend(1);
    glview_shot_take(cap_take, 0);
    g_cap.tile++;
}

/* ---- frames ---- */

static void screen_kind(char *out, size_t cap) {
    str_copy(out, cap, g_loading_on ? "loading" : !race_active() ? "menus" : replay_file_active() ? "replay" : "monitor");
}

int theme_draw(void) {
    uint64_t now;
    const Page *page;
    char kind[16];
    int w, h;
    if (!g_theme.active) return 0;
    now = thread_now_us();
    g_theme.dt = g_theme.last_us ? (float)((double)(now - g_theme.last_us) * 1e-6) : 0.0f;
    if (g_theme.dt > 0.5f) g_theme.dt = 0.5f;
    g_theme.last_us = now;
    g_theme.frame++;
    g_theme.frame_us = 0;
    theme_api_frame();
    if (g_fail_test && g_theme.frames == 30) {
        /* "themefail=": the theme's on_frame replaced by one that fails that way. */
        static const char *const k_fail[3] = {"function on_frame() local t = nil; return t.boom end",
                                              "function on_frame() local n = 0; while true do n = n + 1 end end",
                                              "function on_frame() local t = {}; for i = 1, 1e9 do t[i] = string.rep('x', 1048576) .. i end end"};
        if (luaL_loadstring(g_theme.L, k_fail[g_fail_test - 1]) != LUA_OK || lua_pcall(g_theme.L, 0, 0, 0) != LUA_OK) lua_pop(g_theme.L, 1);
        theme_logf("theme: test word themefail=%s: on_frame replaced", g_fail_test == 1 ? "error" : g_fail_test == 2 ? "loop" : "memory");
    }
    if (g_lang_at && g_theme.frames == (unsigned)g_lang_at) {
        char path[700];
        snprintf(path, sizeof(path), "%s/%s", g_root, g_lang_to);
        theme_logf("theme: test word themelangat: the dictionary %s: %s", path, lang_load_file(path) ? "read" : "not read");
        lang_set_file(path);
    }
    /* The window's size, the dictionary, the screen the game shows: the theme told first. */
    w = (int)display_screen_w();
    h = (int)display_screen_h();
    if ((w != g_theme.sw || h != g_theme.sh) && theme_fn("on_resize")) {
        g_theme.sw = w;
        g_theme.sh = h;
        theme_api_push_screen(g_theme.L);
        if (!theme_call(1, 0, "on_resize")) return 0;
    }
    g_theme.sw = w;
    g_theme.sh = h;
    if (!str_eq(g_theme.lang_file, lang_file())) {
        str_copy(g_theme.lang_file, sizeof(g_theme.lang_file), lang_file());
        theme_api_language();
        if (theme_fn("on_language")) {
            lua_pushstring(g_theme.L, g_theme.texts_file);
            if (!theme_call(1, 0, "on_language")) return 0;
        }
    }
    screen_kind(kind, sizeof(kind));
    page = nav_page();
    if (!str_eq(kind, g_theme.screen_kind) || !str_eq(page ? page->name : "", g_theme.page_name)) {
        str_copy(g_theme.screen_kind, sizeof(g_theme.screen_kind), kind);
        str_copy(g_theme.page_name, sizeof(g_theme.page_name), page ? page->name : "");
        if (theme_fn("on_screen")) {
            lua_pushstring(g_theme.L, kind);
            lua_pushstring(g_theme.L, g_theme.page_name);
            if (!theme_call(2, 0, "on_screen")) return 0;
        }
    }
    if (theme_fn("on_frame")) {
        lua_pushnumber(g_theme.L, g_theme.dt);
        if (!theme_call(1, 0, "on_frame")) return 0;
    }
    g_theme.frames++;
    g_theme.total_us += g_theme.frame_us;
    if (g_theme.frame_us > g_theme.worst_us) g_theme.worst_us = g_theme.frame_us;
    cap_tile();
    if (g_cap.n && !theme_capturing() && g_cap.done++ == 30 && g_cap.quit) {
        theme_logf("themesizes: the pictures taken, the test ends");
        plat_exit();
    }
    return g_theme.active;
}

/* The loading screen (loadbar.h): on_loading(fraction), between the frame's start and its presentation. */
static int theme_loading_draw(float fraction) {
    int ok;
    if (!g_theme.active || !theme_fn("on_loading")) return 0;
    g_loading_on = 1;
    g_theme.frame++;
    theme_api_frame();
    if (!str_eq(g_theme.screen_kind, "loading")) {
        str_copy(g_theme.screen_kind, sizeof(g_theme.screen_kind), "loading");
        if (theme_fn("on_screen")) {
            lua_pushstring(g_theme.L, "loading");
            lua_pushstring(g_theme.L, "");
            if (!theme_call(2, 0, "on_screen")) {
                g_loading_on = 0;
                return 0;
            }
        }
        if (!theme_fn("on_loading")) {
            g_loading_on = 0;
            return 0;
        }
    }
    lua_pushnumber(g_theme.L, fraction);
    ok = theme_call(1, 0, "on_loading");
    g_loading_on = 0;
    return ok && g_theme.active;
}

void theme_report(char *out, size_t cap) {
    snprintf(out, cap, "theme: %s%s%s, Lua %u KiB (peak %u KiB of %u KiB), fonts and atlas %u KiB, %u frames, %.3f ms a frame (worst %.3f ms)",
             g_theme.active ? "\"" : "", g_theme.active ? g_theme.name : "none", g_theme.active ? "\"" : "", (unsigned)(g_theme.mem_used >> 10),
             (unsigned)(g_theme.mem_peak >> 10), (unsigned)(g_theme.mem_limit >> 10), themefont_bytes() >> 10, g_theme.frames,
             g_theme.frames ? (double)g_theme.total_us / 1000.0 / (double)g_theme.frames : 0.0, (double)g_theme.worst_us / 1000.0);
}

/* ---- "themetest": every page in the theme ----
   Each page of the menus is opened in turn (nav_open, as a Do_Page), drawn by the theme for a few frames, its picture
   taken with "themeshots" (<port folder>/themetest/NNN.tga), then checked: the theme drew it (it stays active: the game's
   own drawing never runs), every widget that takes a press has the region the theme drew it in (ui.region, so that a
   press there reaches it), the 3D car shows on the pages of theme.ini's CarView, and the actions work through the
   theme's own input: each navigation button of the page (a GENERIC_ button that only opens a page) pressed on its region
   must open its page; up to three spinners pressed on their right then on their left must come back to their value. One
   line a page in log.txt, then the totals, and the program ends. */
static int g_flow_on;  /* "themeflow" (below) */
static int g_input_on; /* "themeinputtest" (below) */
static struct {
    int on, shots;
    int page, step, frame;
    int total, pages_ok, fallback, widgets, drawn, missing;
    int nav_ok, nav_fail, spin_ok, spin_fail, car_pages, car_ok;
    int sub;
    char name[MENU_NAME], target[MENU_NAME];
} g_tt;

int theme_testing(void) {
    return g_tt.on || g_flow_on || g_input_on;
}

static const Page *tt_page_at(int n) {
    Menu *m = nav_menu();
    int li, pi, k = 0;
    for (li = 0; m && li < m->layer_count; li++) {
        for (pi = 0; pi < m->layers[li].page_count; pi++) {
            if (k++ == n) return &m->layers[li].pages[pi];
        }
    }
    return 0;
}

/* A press of the theme's own input at a point: the pointer there, its left button down and up. */
static void tt_click(float x, float y) {
    ThemeInput in;
    unsigned short none = 0;
    memset(&in, 0, sizeof(in));
    in.mouse = 1;
    in.mx = (int)x;
    in.my = (int)y;
    in.keys = &none;
    theme_input(&in);
    in.buttons = PLAT_MOUSE_LEFT;
    theme_input(&in);
    in.buttons = 0;
    theme_input(&in);
}

/* The page's n-th widget of a check (0 navigation buttons, 1 spinners), with its region; 0 when none is left. */
static const Gizmo *tt_nth(int what, int n, float *x, float *y, float *w, float *h) {
    int i, k = 0, count = theme_api_model_count();
    for (i = 0; i < count; i++) {
        int type, state;
        const Gizmo *g = theme_api_model_gizmo(i, &type, &state);
        const GizmoAction *a;
        if (!g || state != WIDGET_SHOWN || type == THEME_W_NAVBAR) continue;
        if (what == 0) {
            int li, pi;
            /* (a Do_Page to a page the OSC does not have opens nothing in the game either) */
            if (type != THEME_W_BUTTON || strncmp(g->kind, "GENERIC_", 8) != 0 || gizmo_action(g, GIZMO_RUN_CODE) ||
                !(a = gizmo_action(g, GIZMO_DO_PAGE)) || nav_is(a->value) || !menu_find_page(nav_menu(), a->value, &li, &pi))
                continue;
        } else if (type != THEME_W_SPINNER || apps_spinner_heavy(g)) {
            continue;
        }
        if (!theme_api_region_of(g, x, y, w, h)) continue;
        /* A navigation button: a point of its region no later region covers (a widget the page puts over another takes
           the press there, in the game as in the theme), its middle when free. A spinner is pressed at its region's two
           ends (its arrows). */
        if (what == 0 && !theme_api_free_point(g, x, y, w, h)) continue;
        if (k++ == n) return g;
    }
    return 0;
}

/* ---- "themeflow": the whole way through the theme's own input ----
   The main menu's button the theme names "go" (ui.region("go", ...): Pit Wall's PISTE: the mode's circuit page, then its
   LOAD CIRCUIT), the track loaded, the monitor's DRIVE (APP_BUTTON_TOREALTIME, where the theme drew it), five seconds in
   the car, back to the monitor (the game's way: race_stop_drive, as Exit To Monitor), the monitor's LEAVE TRACK
   (APP_BUTTON_BACKTOMAIN), the main menu again, EXIT (APP_BUTTON_EXITGAME) and EXIT GAME's EXIT: the program ends. Each
   step pressed where the theme drew it, through on_input; a line of log.txt each. */
static struct {
    int on, step, frames;
    int laps; /* "themeflowlaps=N": in the car until the player's lap N (a test word drives: "mppilot=V"), else 5 s */
} g_flow;

static int flow_press_kind(const char *kind) {
    int i, n = theme_api_model_count();
    for (i = 0; i < n; i++) {
        int type, state;
        float x, y, w, h;
        const Gizmo *g = theme_api_model_gizmo(i, &type, &state);
        if (g && state == WIDGET_SHOWN && str_eq(g->kind, kind) && theme_api_region_of(g, &x, &y, &w, &h)) {
            tt_click(x + w * 0.5f, y + h * 0.5f);
            return 1;
        }
    }
    return 0;
}

static const char *const k_flow_check = "local s = game.setup() local m = game.map() local t = game.trace() local h = game.hud() local st = game.standings() local sh = car.sheet() local up = car.upgrades() local d = sys.date() local laps = game.laps(1) local function n(x) return x and #x or 0 end local tyre = h and h.tyres and h.tyres[1] sys.log(string.format(\"apicheck: setup %d lines (first %s %s = %s), map %s path %d pit %d cars %d, trace current %d last %d best %d samples, laps of P1 %d, hud throttle %s fuel_l %s tyre1 %s/%s/%s %s kPa wear %s oil %s, standings %d (P1 lap_dist %s best_s1 %s pits %s), sheet power %s W at %s rpm mass %s kg %s, upgrades %d, date %04d-%02d-%02d %02d:%02d\",   n(s), s[1] and s[1].group or \"-\", s[1] and s[1].label or \"-\", s[1] and s[1].text or \"-\", m and \"yes\" or \"no\", m and n(m.path) or 0, m and n(m.pit) or 0, m and n(m.cars) or 0,   t.current and n(t.current.samples) or 0, t.last and n(t.last.samples) or 0, t.best and n(t.best.samples) or 0, n(laps),   tostring(h and h.throttle), tostring(h and h.fuel_l), tostring(tyre and tyre.temps[1]), tostring(tyre and tyre.temps[2]), tostring(tyre and tyre.temps[3]), tostring(tyre and tyre.pressure), tostring(tyre and tyre.wear), tostring(h and h.oil),   n(st), tostring(st[1] and st[1].lap_dist), tostring(st[1] and st[1].best_s1), tostring(st[1] and st[1].pits),   tostring(sh and sh.power), tostring(sh and sh.power_rpm), tostring(sh and sh.mass), tostring(sh and sh.engine), n(up), d.year or 0, d.month or 0, d.day or 0, d.hour or 0, d.min or 0)) local p1 = st[1] or {} local rec = game.records() local ctl = game.controllers() sys.log(string.format(\"apicheck 2: P1 number %s x %s y %s last_laps %d finish_t %s dnf_why %s; records %d tracks; controllers %d; map sectors %d pit %d; sheet team %s odometer %s sell %s\",   tostring(p1.number), tostring(p1.x), tostring(p1.y), n(p1.last_laps), tostring(p1.finish_t), tostring(p1.dnf_why), n(rec), n(ctl), m and n(m.sectors) or 0, m and n(m.pit) or 0,   tostring(sh and sh.full_team), tostring(sh and sh.odometer), tostring(sh and sh.sell_price))) local nx = game.next() sys.log(string.format(\"apicheck 3: next %s, %s opponents, practice %s qualifying %s warmup %s, race %s laps / %s min / length %s (%s), start %s (%s), weather %s\",   tostring(nx.mode), tostring(nx.opponents), tostring(nx.practice), tostring(nx.qualifying), tostring(nx.warmup), tostring(nx.race_laps), tostring(nx.race_minutes),   tostring(nx.race_length), tostring(nx.finish), tostring(nx.start_time), tostring(nx.start_minutes), tostring(nx.weather or nx.weather_index))) ";

static void flow_frame(void) {
    float x, y, w, h;
    if (!g_flow.on) return;
    g_flow.frames++;
    switch (g_flow.step) {
    case 0:
        if (g_flow.frames < 90 || !nav_is("MAIN MENU")) break;
        if (theme_api_region_tag("go", &x, &y, &w, &h)) {
            tt_click(x + w * 0.5f, y + h * 0.5f);
            theme_logf("themeflow: the main menu's \"go\" pressed (page now %s)", nav_page() ? nav_page()->name : "-");
            g_flow.step = 1;
            g_flow.frames = 0;
        } else if (g_flow.frames > 300) {
            theme_logf("themeflow: the theme names no \"go\" button: stopped");
            g_flow.on = 0;
        }
        break;
    case 1:
        if (race_active() && nav_is("MONITORPAGE") && g_flow.frames > 120) {
            theme_logf("themeflow: the track loaded, the monitor shown by the theme: %s", g_theme.active ? "yes" : "no");
            if (flow_press_kind("APP_BUTTON_TOREALTIME")) theme_logf("themeflow: the monitor's DRIVE pressed");
            g_flow.step = 2;
            g_flow.frames = 0;
        } else if (g_flow.frames > 6000) {
            theme_logf("themeflow: no session after the \"go\": stopped (page %s)", nav_page() ? nav_page()->name : "-");
            g_flow.on = 0;
        }
        break;
    case 2:
        if (race_driving() && g_flow.frames > 300 && (g_flow.laps <= 0 || race_lap() >= g_flow.laps || g_flow.frames > 60 * 60 * 5)) {
            if (g_flow.laps > 0) theme_logf("themeflow: the player's lap %d reached", race_lap());
            theme_logf("themeflow: in the car for %d frames, back to the monitor", g_flow.frames);
            race_stop_drive();
            g_flow.step = 3;
            g_flow.frames = 0;
        } else if (!race_driving() && g_flow.frames > 600) {
            theme_logf("themeflow: DRIVE did not put the player in the car: stopped");
            g_flow.on = 0;
        }
        break;
    case 3:
        if (!race_driving() && g_flow.frames > 90) {
            theme_logf("themeflow: the monitor again (page %s)", nav_page() ? nav_page()->name : "-");
            /* the interface's readers of the session, called as a theme calls them (game.setup, map, trace...) */
            if (g_theme.L && luaL_loadstring(g_theme.L, k_flow_check) == LUA_OK) theme_call(0, 0, "themeflow's check");
            else if (g_theme.L) lua_pop(g_theme.L, 1);
            if (flow_press_kind("APP_BUTTON_BACKTOMAIN")) theme_logf("themeflow: the monitor's LEAVE TRACK pressed");
            g_flow.step = 4;
            g_flow.frames = 0;
        }
        break;
    case 4:
        if (!race_active() && nav_is("MAIN MENU") && g_flow.frames > 90) {
            theme_logf("themeflow: the session left, the main menu again");
            if (flow_press_kind("APP_BUTTON_EXITGAME")) theme_logf("themeflow: EXIT pressed (page now %s)", nav_page() ? nav_page()->name : "-");
            g_flow.step = 5;
            g_flow.frames = 0;
        } else if (g_flow.frames > 1200) {
            theme_logf("themeflow: not back to the main menu (page %s): stopped", nav_page() ? nav_page()->name : "-");
            g_flow.on = 0;
        }
        break;
    case 5:
        if (nav_is("EXIT GAME") && g_flow.frames > 60) {
            theme_logf("themeflow: EXIT GAME shown by the theme; its EXIT pressed: the game ends");
            g_flow.step = 6;
            flow_press_kind("APP_BUTTON_EXITGAME");
        }
        break;
    default:
        break;
    }
}

void theme_drive_frame(void) {
    flow_frame();
}

static void tt_end(void) {
    char line[400];
    theme_logf("themetest: %d pages in the theme \"%s\", %d drawn by it, %d fell back to the game's look; %d widgets, %d drawn where they take "
               "a press, %d not; navigation %d ok, %d failed; spinners %d ok, %d failed; the 3D car on %d of %d car pages",
               g_tt.total, g_theme.name, g_tt.pages_ok, g_tt.fallback, g_tt.widgets, g_tt.drawn, g_tt.missing, g_tt.nav_ok, g_tt.nav_fail,
               g_tt.spin_ok, g_tt.spin_fail, g_tt.car_ok, g_tt.car_pages);
    theme_report(line, sizeof(line));
    theme_logf("%s", line);
    g_tt.on = 0;
    plat_exit();
}

/* ---- "themeinputtest": the wheel and the pad's cross through the theme's input ----
   "themeinputtest" (with "themeinputon=NAME", PROFILE_NATIONALITY by default, '+' for a space; not "page=", which
   main.c reads): that page in the theme; the wheel turned three notches backward over its first list (where the theme
   drew it), as the mouse gives it, then the pad's cross pressed and let go with the pointer on its first navigation
   button, as a PC's gamepad or the PS Vita's cross gives them (the stick having brought the pointer there). Lines of
   log.txt: the list's first row shown in the theme's rows before and after (its place in the theme, ui.first), the page
   the cross opened; then the program ends.
   "themeinputon=tab:B:I": the page is the navbar's tab I (from 0) of branch B, opened as a press on that tab (its branch
   stays open, as the game shows the page then). "themeinputshot": pictures through the test,
   <port folder>/themeinput/NN.tga (the page opened, then after each press). "themeinputbranch=N": instead of the wheel and
   the cross, the navbar's branch N pressed where the theme drew its button (the middle of its region), with the mouse,
   then again with the pad's cross; the page and the branch open after each press in log.txt (the game folds an open
   branch, and opens a folded one on the main menu). */
static struct {
    int step, frame, shot, branch, tab_b, tab_i;
    char page[MENU_NAME], target[MENU_NAME];
} g_ti;

static void ti_shot(void) {
    char path[PATH_CAP];
    if (!g_ti.shot) return;
    snprintf(path, sizeof(path), "%s/themeinput", plat_port_dir());
    plat_mkdir(path);
    snprintf(path, sizeof(path), "%s/themeinput/%02d.tga", plat_port_dir(), g_ti.shot);
    glview_shot(path);
    theme_logf("themeinputtest: picture %s (page %s, branch open %d)", path, nav_page() ? nav_page()->name : "-", g_theme.host->branch());
    g_ti.shot++;
}

static void ti_send(float x, float y, int wheel, unsigned pressed, unsigned held) {
    ThemeInput in;
    unsigned short none = 0;
    memset(&in, 0, sizeof(in));
    in.mouse = 1;
    in.mx = (int)x;
    in.my = (int)y;
    in.keys = &none;
    in.wheel = wheel;
    in.pad_pressed = pressed;
    in.pad_held = held;
    in.lx = in.ly = in.rx = in.ry = 128;
    theme_input(&in);
}

/* "themeinputbranch=N": the branch's button pressed at the middle of the region the theme drew it in, with the mouse
   (pad 0) or with the pad's cross at the pointer (pad 1). */
static void ti_branch_press(int pad) {
    int i, count = theme_api_model_count(), was = g_theme.host->branch();
    float x, y, w, h;
    for (i = 0; i < count; i++) {
        int type, state;
        const Gizmo *g = theme_api_model_gizmo(i, &type, &state);
        if (!g || type != THEME_W_BUTTON || g->branch != g_ti.branch || state != WIDGET_SHOWN) continue;
        if (!theme_api_region_of(g, &x, &y, &w, &h)) {
            theme_logf("themeinputtest: the branch %d's button %s: no region drawn", g_ti.branch, g->kind);
            return;
        }
        ti_send(x + w * 0.5f, y + h * 0.5f, 0, 0, 0);
        if (pad) {
            ti_send(x + w * 0.5f, y + h * 0.5f, 0, PLAT_BTN_CROSS, PLAT_BTN_CROSS);
            ti_send(x + w * 0.5f, y + h * 0.5f, 0, 0, 0);
        } else {
            ThemeInput in;
            unsigned short none = 0;
            memset(&in, 0, sizeof(in));
            in.mouse = 1;
            in.mx = (int)(x + w * 0.5f);
            in.my = (int)(y + h * 0.5f);
            in.keys = &none;
            in.lx = in.ly = in.rx = in.ry = 128;
            in.buttons = PLAT_MOUSE_LEFT;
            theme_input(&in);
            in.buttons = 0;
            theme_input(&in);
        }
        theme_logf("themeinputtest: the branch %d's button pressed with the %s at its region's middle (%.0f, %.0f; region %.0f x %.0f at "
                   "%.0f, %.0f): the page is now %s, the branch open %d (it was %d)",
                   g_ti.branch, pad ? "pad's cross" : "mouse", x + w * 0.5f, y + h * 0.5f, w, h, x, y, nav_page() ? nav_page()->name : "-",
                   g_theme.host->branch(), was);
        return;
    }
    theme_logf("themeinputtest: no button of the branch %d on page %s", g_ti.branch, nav_page() ? nav_page()->name : "-");
}

static void input_test_frame(void) {
    int i, count;
    float x, y, w, h;
    if (!g_input_on) return;
    g_ti.frame++;
    if (!g_theme.active) {
        theme_logf("themeinputtest: the theme stopped (page %s)", nav_page() ? nav_page()->name : "-");
        g_input_on = 0;
        plat_exit();
        return;
    }
    if (g_ti.step == 0 && g_ti.frame > 60) {
        nav_root();
        if (g_ti.tab_b) {
            /* as the player reaches it: the branch's button on the main menu (its tabs open), then the tab */
            const Layer *lay = nav_layer();
            int k;
            if (!lay || !lay->has_navbar || g_ti.tab_b < 1 || g_ti.tab_b > 3 || g_ti.tab_i < 0 || g_ti.tab_i >= lay->navbar.branch_count[g_ti.tab_b]) {
                theme_logf("themeinputtest: no tab %d of branch %d", g_ti.tab_i, g_ti.tab_b);
                g_input_on = 0;
                plat_exit();
                return;
            }
            for (k = 0; k < lay->gizmo_count && g_theme.host->branch() != g_ti.tab_b; k++) {
                if (lay->gizmos[k].branch == g_ti.tab_b) g_theme.host->press(&lay->gizmos[k], -1, -1);
            }
            g_theme.host->tab(g_ti.tab_b, g_ti.tab_i);
            str_copy(g_ti.page, sizeof(g_ti.page), nav_page() ? nav_page()->name : "-");
            theme_logf("themeinputtest: the navbar's tab %d of branch %d pressed: page %s, the branch open %d", g_ti.tab_i, g_ti.tab_b, g_ti.page,
                       g_theme.host->branch());
        } else if (!nav_open(g_ti.page)) {
            theme_logf("themeinputtest: no page %s", g_ti.page);
        }
        g_ti.step = g_ti.shot || g_ti.branch ? 10 : 1;
        g_ti.frame = 0;
    } else if (g_ti.step >= 10 && g_ti.frame == 10) {
        /* the pictures and the branch's presses, 10 frames apart: picture, mouse, picture, pad, picture */
        int k = g_ti.step - 10;
        if (k % 2 == 0) ti_shot();
        else ti_branch_press(k == 3);
        g_ti.step++;
        g_ti.frame = 0;
        if (!g_ti.branch && k == 0) g_ti.step = 1;
        else if (k == 4) g_ti.step = 3;
    } else if (g_ti.step == 1 && g_ti.frame == 10) {
        count = theme_api_model_count();
        for (i = 0; i < count; i++) {
            int type, state, before, after, k, sel = -1, gf = 0, vis = 0;
            const Gizmo *g = theme_api_model_gizmo(i, &type, &state);
            if (!g || type != THEME_W_LIST || state != WIDGET_SHOWN || !theme_api_region_of(g, &x, &y, &w, &h)) continue;
            before = theme_api_list_first(g);
            for (k = 0; k < 3; k++) ti_send(x + w * 0.5f, y + h * 0.5f, -1, 0, 0);
            after = theme_api_list_first(g);
            theme_logf("themeinputtest: page %s, the wheel 3 notches backward over %s: its first row shown %d -> %d (%d rows; the game's own first %d)",
                       g_ti.page, g->kind, before + 1, after + 1, apps_list_model(g, (int)w, (int)h, 0, 0, &sel, &gf, &vis), gf + 1);
            break;
        }
        if (i == count) theme_logf("themeinputtest: page %s: no list drawn", g_ti.page);
        g_ti.step = 2;
        g_ti.frame = 0;
    } else if (g_ti.step == 2 && g_ti.frame == 10) {
        const Gizmo *g = tt_nth(0, 0, &x, &y, &w, &h);
        if (!g) {
            theme_logf("themeinputtest: page %s: no navigation button drawn", g_ti.page);
        } else {
            str_copy(g_ti.target, sizeof(g_ti.target), gizmo_action(g, GIZMO_DO_PAGE)->value);
            /* the pointer there (the stick brought it), the cross pressed, then let go */
            ti_send(x + w * 0.5f, y + h * 0.5f, 0, 0, 0);
            ti_send(x + w * 0.5f, y + h * 0.5f, 0, PLAT_BTN_CROSS, PLAT_BTN_CROSS);
            ti_send(x + w * 0.5f, y + h * 0.5f, 0, 0, 0);
            theme_logf("themeinputtest: page %s, the pad's cross on %s (it opens %s): the page is now %s: %s", g_ti.page, g->kind, g_ti.target,
                       nav_page() ? nav_page()->name : "-", nav_is(g_ti.target) ? "ok" : "FAILED");
        }
        g_ti.step = 3;
        g_ti.frame = 0;
    } else if (g_ti.step == 3 && g_ti.frame == 10) {
        g_input_on = 0;
        theme_logf("themeinputtest: done");
        plat_exit();
    }
}

void theme_test_frame(void) {
    const Page *pg;
    input_test_frame();
    /* The tests type nothing: a keyboard a page opens (a text box given the keyboard by the button that opened its page:
       MULTIPLAYER ADD SERVER...) is closed at once, as cancelled, so that it hides no page of the pictures. */
    if ((g_tt.on || g_flow.on) && textinput_active()) {
        theme_logf("themetest: the keyboard of %s closed (page %s)", textinput_kind(), nav_page() ? nav_page()->name : "-");
        textinput_cancel();
    }
    flow_frame();
    if (!g_tt.on) return;
    if (!g_theme.active) {
        theme_logf("themetest: the theme stopped at page %s: the game's menus came back (a failure)", g_tt.name);
        g_tt.fallback++;
        tt_end();
        return;
    }
    g_tt.frame++;
    if (g_tt.step == 0) {
        pg = tt_page_at(g_tt.page);
        if (!pg) {
            tt_end();
            return;
        }
        str_copy(g_tt.name, sizeof(g_tt.name), pg->name);
        nav_root();
        nav_open(pg->name);
        g_tt.total++;
        g_tt.step = 1;
        g_tt.frame = 0;
        return;
    }
    if (g_tt.step == 1 && g_tt.frame == 6) {
        /* The page drawn: its picture, its widgets' regions. */
        int i, count = theme_api_model_count(), n = 0, drawn = 0, missing = 0, kinds[THEME_W_TYPES];
        char miss[300] = "";
        size_t mn = 0;
        memset(kinds, 0, sizeof(kinds));
        if (g_tt.shots) {
            char path[PATH_CAP];
            snprintf(path, sizeof(path), "%s/themetest", plat_port_dir());
            plat_mkdir(path);
            snprintf(path, sizeof(path), "%s/themetest/%03d.tga", plat_port_dir(), g_tt.page + 1);
            glview_shot(path);
        }
        for (i = 0; i < count; i++) {
            int type, state;
            float x, y, w, h;
            const Gizmo *g = theme_api_model_gizmo(i, &type, &state);
            if (!g || state < 0) continue;
            kinds[type]++;
            n++;
            if (state != WIDGET_SHOWN || type == THEME_W_NAVBAR || type == THEME_W_TEXT || type == THEME_W_PICTURE || type == THEME_W_SHOWROOM ||
                type == THEME_W_VIEW || type == THEME_W_VIDEO)
                continue;
            if (theme_api_region_of(g, &x, &y, &w, &h)) {
                drawn++;
            } else {
                missing++;
                if (mn < sizeof(miss) - 40) mn += (size_t)snprintf(miss + mn, sizeof(miss) - mn, " %s", g->kind);
            }
        }
        g_tt.widgets += n;
        g_tt.drawn += drawn;
        g_tt.missing += missing;
        g_tt.pages_ok++;
        {
            int car_page = strstr(g_theme.car_pages, g_tt.name) != 0, car = theme_api_car_drawn();
            if (car_page) {
                g_tt.car_pages++;
                g_tt.car_ok += car;
            }
            theme_logf("themetest: page %d %s (shown: %s): %d widgets (%d buttons, %d lists, %d spinners, %d sliders, %d checks, %d text boxes, %d texts, "
                       "%d pictures, %d views), %d drawn where they take a press, %d not%s%s%s",
                       g_tt.page + 1, g_tt.name, nav_page() ? nav_page()->name : "-", n, kinds[THEME_W_BUTTON] + kinds[THEME_W_TOGGLE],
                       kinds[THEME_W_LIST], kinds[THEME_W_SPINNER], kinds[THEME_W_SLIDER], kinds[THEME_W_CHECK], kinds[THEME_W_TEXTBOX],
                       kinds[THEME_W_TEXT], kinds[THEME_W_PICTURE], kinds[THEME_W_SHOWROOM] + kinds[THEME_W_VIEW] + kinds[THEME_W_VIDEO], drawn,
                       missing, missing ? ":" : "", miss, car_page ? (car ? "; the 3D car shown" : "; the 3D car NOT shown") : "");
        }
        g_tt.step = 2;
        g_tt.sub = 0;
        g_tt.frame = 0;
        return;
    }
    if (g_tt.step == 2 && g_tt.frame >= 3) {
        /* The navigation buttons, one each 3 frames: pressed on their region, their page must open. */
        float x, y, w, h;
        const Gizmo *g;
        if (!nav_is(g_tt.name)) {
            nav_root();
            nav_open(g_tt.name);
            g_tt.frame = 0;
            return;
        }
        g = tt_nth(0, g_tt.sub, &x, &y, &w, &h);
        if (!g) {
            g_tt.step = 4;
            g_tt.sub = 0;
            g_tt.frame = 0;
            return;
        }
        str_copy(g_tt.target, sizeof(g_tt.target), gizmo_action(g, GIZMO_DO_PAGE)->value);
        tt_click(x + w * 0.5f, y + h * 0.5f);
        if (!nav_is(g_tt.target) && nav_is(g_tt.name)) tt_click(x + w * 0.5f, y + h * 0.5f);
        if (nav_is(g_tt.target)) {
            g_tt.nav_ok++;
        } else if (!nav_is(g_tt.name)) {
            /* the page opened went on to another one at once (the game's own pages that open another when shown) */
            g_tt.nav_ok++;
            theme_logf("themetest: page %s: %s opened %s, which went on to %s", g_tt.name, g->kind, g_tt.target, nav_page() ? nav_page()->name : "-");
        } else {
            g_tt.nav_fail++;
            theme_logf("themetest: page %s: %s pressed at its place did not open %s (now %s)", g_tt.name, g->kind, g_tt.target,
                       nav_page() ? nav_page()->name : "-");
        }
        g_tt.sub++;
        g_tt.frame = 0;
        return;
    }
    if (g_tt.step == 4 && g_tt.frame >= 3) {
        /* A spinner: its right end then its left one, through the theme's input. */
        float x, y, w, h;
        const Gizmo *g = g_tt.sub < 3 ? tt_nth(1, g_tt.sub, &x, &y, &w, &h) : 0;
        AppsValue a, b, c;
        if (!g) {
            g_tt.step = 0;
            g_tt.page++;
            return;
        }
        apps_widget_value(g, &a);
        tt_click(x + w * 0.97f, y + h * 0.5f);
        apps_widget_value(g, &b);
        tt_click(x + w * 0.03f, y + h * 0.5f);
        apps_widget_value(g, &c);
        if (strcmp(a.text, c.text) == 0) {
            g_tt.spin_ok++;
        } else {
            g_tt.spin_fail++;
            theme_logf("themetest: page %s: the spinner %s went \"%s\" -> \"%s\" -> \"%s\" through the theme", g_tt.name, g->kind, a.text, b.text,
                       c.text);
        }
        g_tt.sub++;
        g_tt.frame = 0;
    }
}

/* ---- test words ---- */

static int g_test_on;

int theme_test_on(void) {
    return g_test_on;
}

void theme_test_words(const char *text) {
    g_test_on = 1;
    const char *t = text ? strstr(text, "theme=") : 0;
    if (t) {
        size_t n = 0;
        t += 6;
        while (t[n] > ' ' && n + 1 < sizeof(g_test_theme)) n++;
        memcpy(g_test_theme, t, n);
        g_test_theme[n] = 0;
    }
    if (text && strstr(text, "themeflow")) {
        const char *l = strstr(text, "themeflowlaps=");
        g_flow.on = 1;
        g_flow_on = 1;
        g_flow.laps = l ? atoi(l + 14) : 0;
    }
    if (text && strstr(text, "themeinputtest")) {
        const char *p = strstr(text, "themeinputon=");
        size_t n = 0;
        g_input_on = 1;
        str_copy(g_ti.page, sizeof(g_ti.page), "PROFILE_NATIONALITY");
        if (p) {
            p += 13;
            while (p[n] > ' ' && n + 1 < sizeof(g_ti.page)) {
                g_ti.page[n] = p[n] == '+' ? ' ' : p[n];
                n++;
            }
            g_ti.page[n] = 0;
            if (strncmp(g_ti.page, "tab:", 4) == 0) {
                g_ti.tab_b = atoi(g_ti.page + 4);
                g_ti.tab_i = strchr(g_ti.page + 4, ':') ? atoi(strchr(g_ti.page + 4, ':') + 1) : 0;
            }
        }
        g_ti.shot = strstr(text, "themeinputshot") != 0;
        p = strstr(text, "themeinputbranch=");
        g_ti.branch = p ? atoi(p + 17) : 0;
    }
    if (text && strstr(text, "themetest")) {
        g_tt.on = 1;
        g_tt.shots = strstr(text, "themeshots") != 0;
    }
    if (text) {
        cap_parse(text);
        g_cap.quit = strstr(text, "themesizequit") != 0;
    }
    t = text ? strstr(text, "themelangat=") : 0;
    if (t) {
        const char *c = strchr(t, ':');
        size_t n = 0;
        g_lang_at = atoi(t + 12);
        if (c) {
            c++;
            while (c[n] > ' ' && n + 1 < sizeof(g_lang_to)) n++;
            memcpy(g_lang_to, c, n);
            g_lang_to[n] = 0;
        }
    }
    t = text ? strstr(text, "themefail=") : 0;
    if (t) {
        t += 10;
        g_fail_test = strncmp(t, "error", 5) == 0 ? 1 : strncmp(t, "loop", 4) == 0 ? 2 : strncmp(t, "memory", 6) == 0 ? 3 : 0;
    }
}
