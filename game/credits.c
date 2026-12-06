/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "credits.h"

#include "apps.h"
#include "common.h"
#include "fsutil.h"
#include "gamerand.h"
#include "nav.h"
#include "profile.h"
#include "rfm.h"
#include "ui.h"

#include <strings.h>

enum { LINE_TEXT, LINE_TITLE, LINE_SUBTITLE, LINE_PICTURE };

typedef struct CreditLine {
    char text[96];
    int type;
    int w, h; /* a picture's size, 0 when the menu's files do not have it */
} CreditLine;

static CreditLine *g_lines;
static int g_count;
static int g_mod = -1;          /* the file loaded: 0 the game's, 1 the mod's */
static char g_rfm_stem[64];
static float g_offset;
/* Port's speed: the game's is not established (M). */
#define CREDITS_SPEED_PX_PER_FRAME 0.5f

void credits_reset(void) {
    g_offset = 0.0f;
}

static void add_line(int type, const char *text) {
    CreditLine *l;
    g_lines = xrealloc(g_lines, (size_t)(g_count + 1) * sizeof(CreditLine));
    l = &g_lines[g_count++];
    memset(l, 0, sizeof(*l));
    l->type = type;
    str_copy(l->text, sizeof(l->text), text);
    if (type == LINE_PICTURE) ui_surface_size(text, &l->w, &l->h);
}

static void load(int mod) {
    const Rfm *rfm = apps_rfm();
    const char *root = apps_root();
    char rel[128], dir[PATH_CAP], name[128], path[PATH_CAP], *p;
    uint8_t *data = 0;
    size_t size = 0, n;
    int next = LINE_TEXT;
    g_count = 0;
    g_mod = mod;
    g_offset = 0.0f;
    str_copy(g_rfm_stem, sizeof(g_rfm_stem), rfm ? rfm->stem : "");
    rfm_config_value(root, "OptionsDir", "UIData\\", rel, sizeof(rel));
    for (p = rel; *p; p++) {
        if (*p == '\\') *p = '/';
    }
    n = strlen(rel);
    while (n > 0 && rel[n - 1] == '/') rel[--n] = 0;
    if (!resolve_from(root, rel, dir, sizeof(dir))) return;
    if (mod) snprintf(name, sizeof(name), "%sCREDITS.txt", g_rfm_stem);
    else str_copy(name, sizeof(name), "credits.txt");
    if (!find_ci(dir, name, path, sizeof(path)) || !read_file(path, &data, &size)) return;
    {
        char *line = (char *)data;
        while (line && line < (char *)data + size) {
            char *nl = memchr(line, '\n', (size_t)((char *)data + size - line));
            char text[96];
            size_t len = nl ? (size_t)(nl - line) : (size_t)((char *)data + size - line);
            if (len > 0 && line[len - 1] == '\r') len--;
            if (len >= sizeof(text)) len = sizeof(text) - 1;
            memcpy(text, line, len);
            text[len] = 0;
            line = nl ? nl + 1 : 0;
            if (strcasecmp(str_trim(text), "<GRAPHIK>") == 0) {
                next = LINE_PICTURE;
                continue;
            }
            if (strcasecmp(str_trim(text), "<TITEL>") == 0) {
                next = LINE_TITLE;
                continue;
            }
            if (strcasecmp(str_trim(text), "<UNTERTITEL>") == 0) {
                next = LINE_SUBTITLE;
                continue;
            }
            if (next == LINE_PICTURE && !str_trim(text)[0]) continue;
            if (strcasecmp(str_trim(text), "<your name here>") == 0) {
                int count = profile_scan(root);
                str_copy(text, sizeof(text), count > 0 ? profile_name(game_rand() % count) : "");
            }
            add_line(next, next == LINE_PICTURE ? str_trim(text) : text);
            next = LINE_TEXT;
        }
    }
    free(data);
}

static const char *line_font(const Attribute *a, int type) {
    return ui_attr_font(a, type == LINE_TITLE ? 1 : type == LINE_SUBTITLE ? 2 : 0);
}

static int line_height(const Attribute *a, const CreditLine *l) {
    if (l->type == LINE_PICTURE) return l->h;
    return (int)ui_font_height(line_font(a, l->type));
}

/* The list of the page's state loaded (Toggle Credits, the series). */
static void ensure(void) {
    const Rfm *rfm = apps_rfm();
    int mod = nav_credits_toggles() & 1;
    if (mod != g_mod || strcmp(g_rfm_stem, rfm ? rfm->stem : "") != 0) load(mod);
}

int credits_lines(int *mod) {
    ensure();
    *mod = g_mod == 1;
    return g_count;
}

const char *credits_line(int i, int *kind, int *w, int *h) {
    if (i < 0 || i >= g_count) return 0;
    *kind = g_lines[i].type;
    *w = g_lines[i].w;
    *h = g_lines[i].h;
    return g_lines[i].text;
}

void credits_draw(const Gizmo *g, const Attribute *a, int w, int h) {
    int i, y, total = 0;
    ensure();
    for (i = 0; i < g_count; i++) total += line_height(a, &g_lines[i]);
    y = g->y + h - (int)g_offset;
    ui_clip(g->x, g->y, w, h);
    for (i = 0; i < g_count; i++) {
        const CreditLine *l = &g_lines[i];
        int lh = line_height(a, l);
        if (y + lh >= g->y && y < g->y + h) {
            if (l->type == LINE_PICTURE) {
                if (l->w > 0) ui_surface(l->text, g->x + (w - l->w) / 2, y, l->w, l->h);
            } else if (l->text[0]) {
                ui_text_box(line_font(a, l->type), g->x, y, w, lh, 'c', 0, l->text);
            }
        }
        y += lh;
    }
    ui_unclip();
    /* Up the box; the last line gone above it, the credits start again from the bottom. A menu theme's reading of the
       widget (ui_capturing) draws nothing and moves nothing. */
    if (ui_capturing()) return;
    g_offset += CREDITS_SPEED_PX_PER_FRAME;
    if (g_offset > (float)(h + total)) g_offset = 0.0f;
}
