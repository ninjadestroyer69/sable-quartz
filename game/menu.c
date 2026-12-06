/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "menu.h"

#include "lang.h"

#include <strings.h>

/* A widget's own Offset keys while the OSC is read (Menu.own). */
typedef struct OwnOffsets {
    int pairs[ATTR_OFFSETS][2];
    int count;
} OwnOffsets;

static void push_gizmo(Gizmo **items, int *count, int *cap, const Gizmo *gizmo) {
    if (*count == *cap) {
        *cap = *cap ? *cap * 2 : 16;
        *items = xrealloc(*items, (size_t)*cap * sizeof(Gizmo));
    }
    (*items)[(*count)++] = *gizmo;
}

static void push_page(Layer *layer, const Page *page) {
    int i;
    for (i = 0; i < layer->page_count; i++) {
        if (str_eq(layer->pages[i].name, page->name)) {
            free(layer->pages[i].gizmos);
            layer->pages[i] = *page;
            return;
        }
    }
    if (layer->page_count == layer->page_cap) {
        layer->page_cap = layer->page_cap ? layer->page_cap * 2 : 8;
        layer->pages = xrealloc(layer->pages, (size_t)layer->page_cap * sizeof(Page));
    }
    layer->pages[layer->page_count++] = *page;
}

static int branch_of(const char *code) {
    if (str_eq(code, "Select Menu One")) return 1;
    if (str_eq(code, "Select Menu Two")) return 2;
    if (str_eq(code, "Select Menu Three")) return 3;
    return 0;
}

static void read_sounds(const OscNode *node, char sounds[GIZMO_SOUNDS][GIZMO_SOUND_NAME]) {
    static const char *const keys[GIZMO_SOUNDS] = {"Sound_Click", "Sound_Focus", "Sound_Release"};
    int i;
    for (i = 0; i < GIZMO_SOUNDS; i++) {
        const char *value = osc_prop(node, keys[i]);
        if (value && value[0]) {
            str_copy(sounds[i], GIZMO_SOUND_NAME, value);
        }
    }
}

/* Actions="Click" / "Release" / "Focus" / "LostFocus" (spec_pc_video 9.8.2), without case as the game reads them. */
static int action_trigger(const char *value) {
    if (!value) return GIZMO_ON_OTHER;
    if (strcasecmp(value, "Click") == 0) return GIZMO_ON_CLICK;
    if (strcasecmp(value, "Release") == 0) return GIZMO_ON_RELEASE;
    if (strcasecmp(value, "Focus") == 0) return GIZMO_ON_FOCUS;
    if (strcasecmp(value, "LostFocus") == 0) return GIZMO_ON_LOSTFOCUS;
    return GIZMO_ON_OTHER;
}

/* A widget's key read without case, as the game's widget reader compares them (sub_50E980). */
static const char *prop_nocase(const OscNode *node, const char *key) {
    const OscNode *child;
    for (child = node ? node->child : 0; child; child = child->next) {
        if (child->key && strcasecmp(child->key, key) == 0 && child->value && !child->child) return child->value;
    }
    return 0;
}

static const TipStyle k_tip_default = {"", "", 0xFF000000u, "ToolTip_bg_01.tga", 0, "FTIM14BLKOUTLINED", {1.2f, 1.2f}, 0xFFFFFFFFu};

const TipStyle *menu_tip(const Menu *menu, int tip) {
    return menu && tip > 0 && tip <= menu->tip_count ? &menu->tips[tip - 1] : &k_tip_default;
}

/* Four integers a, r, g, b (0 to 255) to the port's RGBA8. */
static unsigned tip_argb(const char *value, unsigned def) {
    int v[4];
    if (osc_tuple(value, v, 4) < 4) return def;
    return ((unsigned)(v[0] & 255) << 24) | ((unsigned)(v[3] & 255) << 16) | ((unsigned)(v[2] & 255) << 8) | (unsigned)(v[1] & 255);
}

/* TOOLTIP2, TOOLTIP3 and the ToolTip... style keys (spec_interface_restante 4.1): a TipStyle of the menu when the widget
   gives any, else 0 (the defaults of sub_4FC8E0). */
static int read_tip(Menu *menu, const OscNode *node) {
    static const char *const keys[] = {"TOOLTIP2", "TOOLTIP3", "ToolTipBGColorARGB", "ToolTipBGMap", "ToolTipTextJustification",
                                       "ToolTipFont", "ToolTipFontScale", "ToolTipFontColorARGB"};
    TipStyle t = k_tip_default;
    const char *v;
    size_t k;
    int any = 0;
    for (k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) any |= prop_nocase(node, keys[k]) != 0;
    if (!any || !menu) return 0;
    if ((v = prop_nocase(node, "TOOLTIP2"))) str_copy(t.line2, sizeof(t.line2), lang_tr(v));
    if ((v = prop_nocase(node, "TOOLTIP3"))) str_copy(t.line3, sizeof(t.line3), lang_tr(v));
    t.bg = tip_argb(prop_nocase(node, "ToolTipBGColorARGB"), t.bg);
    if ((v = prop_nocase(node, "ToolTipBGMap"))) str_copy(t.bg_map, sizeof(t.bg_map), strcasecmp(v, "none") == 0 ? "" : v);
    if ((v = prop_nocase(node, "ToolTipTextJustification"))) t.just = atoi(v);
    if ((v = prop_nocase(node, "ToolTipFont"))) str_copy(t.font, sizeof(t.font), v);
    if ((v = prop_nocase(node, "ToolTipFontScale"))) {
        const char *p = v;
        int i;
        for (i = 0; i < 2; i++) {
            char *end;
            float f;
            while (*p == '(' || *p == ',' || *p == ' ') p++;
            f = strtof(p, &end);
            if (end == p) break;
            t.scale[i] = f;
            p = end;
        }
    }
    t.color = tip_argb(prop_nocase(node, "ToolTipFontColorARGB"), t.color);
    if (menu->tip_count == menu->tip_cap) {
        menu->tip_cap = menu->tip_cap ? menu->tip_cap * 2 : 8;
        menu->tips = xrealloc(menu->tips, (size_t)menu->tip_cap * sizeof(TipStyle));
    }
    menu->tips[menu->tip_count++] = t;
    return menu->tip_count;
}

static void read_gizmo(Menu *menu, const OscNode *node, Gizmo *gizmo) {
    int pos[4];
    int size[4];
    const OscNode *action;
    memset(gizmo, 0, sizeof(*gizmo));
    read_sounds(node, gizmo->sounds);
    str_copy(gizmo->kind, sizeof(gizmo->kind), node->value);
    str_copy(gizmo->name, sizeof(gizmo->name), osc_prop(node, "Name"));
    str_copy(gizmo->attribute, sizeof(gizmo->attribute), osc_prop(node, "AttributeSet"));
    /* Caption1 and ToolTip in the language of the dictionary read at the OSC's reading (sub_50E980, spec_langue 2.2);
       Caption2 and Caption3 never. */
    str_copy(gizmo->caption, sizeof(gizmo->caption), lang_tr(osc_prop(node, "Caption1")));
    str_copy(gizmo->caption2, sizeof(gizmo->caption2), osc_prop(node, "Caption2"));
    str_copy(gizmo->caption3, sizeof(gizmo->caption3), osc_prop(node, "Caption3"));
    str_copy(gizmo->tooltip, sizeof(gizmo->tooltip), lang_tr(prop_nocase(node, "TOOLTIP")));
    gizmo->tip = read_tip(menu, node);
    /* Caption2's first letter, C, L or R without case, sets a text widget's justification (sub_4FDED0); any other
       Caption2 (columns, a toggle's caption, nothing) leaves the class's own (align 0). */
    gizmo->align = 0;
    if (osc_prop(node, "Caption2") && osc_prop(node, "Caption2")[0]) {
        char c = (char)tolower((unsigned char)osc_prop(node, "Caption2")[0]);
        if (c == 'c' || c == 'l' || c == 'r') gizmo->align = c;
    }
    if (osc_tuple(osc_prop(node, "Position"), pos, 4) >= 2) {
        gizmo->x = pos[0];
        gizmo->y = pos[1];
    }
    if (osc_tuple(osc_prop(node, "Width_Height"), size, 4) >= 2) {
        gizmo->w = size[0];
        gizmo->h = size[1];
    }
    /* The widget's own Offset=(x,y) keys, in the file's order (sub_50E980 adds each to the widget's list; the garage's
       basic sliders carry four), kept until the end of the reading (own_offsets). */
    {
        OwnOffsets own;
        memset(&own, 0, sizeof(own));
        for (action = node->child; action; action = action->next) {
            int pair[2] = {0, 0};
            if (!action->key || strcasecmp(action->key, "Offset") != 0 || !action->value || action->child) continue;
            if (own.count >= ATTR_OFFSETS) break;
            osc_tuple(action->value, pair, 2);
            own.pairs[own.count][0] = pair[0];
            own.pairs[own.count][1] = pair[1];
            own.count++;
        }
        if (own.count && menu) {
            if (menu->own_count == menu->own_cap) {
                menu->own_cap = menu->own_cap ? menu->own_cap * 2 : 8;
                menu->own = xrealloc(menu->own, (size_t)menu->own_cap * sizeof(OwnOffsets));
            }
            menu->own[menu->own_count++] = own;
            gizmo->attr_own = -menu->own_count;
        }
    }
    for (action = node->child; action; action = action->next) {
        const OscNode *item;
        int trigger;
        if (!str_eq(action->key, "Actions")) {
            continue;
        }
        trigger = action_trigger(action->value);
        for (item = action->child; item; item = item->next) {
            int type = 0;
            if (!item->value) {
                continue;
            }
            if (str_eq(item->key, "Do_Page")) {
                type = GIZMO_DO_PAGE;
            } else if (str_eq(item->key, "Do_Last_Page")) {
                type = GIZMO_LAST_PAGE;
            } else if (str_eq(item->key, "SimulateClick")) {
                type = GIZMO_SIMULATE_CLICK;
            } else if (str_eq(item->key, "Run_Code")) {
                int branch = branch_of(item->value);
                if (branch) {
                    gizmo->branch = branch;
                    gizmo->branch_trigger = trigger;
                } else if (strncasecmp(item->value, "SOUND -", 7) != 0) {
                    type = GIZMO_RUN_CODE;
                }
            }
            if (type && gizmo->action_count < GIZMO_ACTIONS) {
                gizmo->actions[gizmo->action_count].type = type;
                gizmo->actions[gizmo->action_count].trigger = trigger;
                str_copy(gizmo->actions[gizmo->action_count].value, MENU_NAME, item->value);
                gizmo->action_count++;
            }
        }
    }
}

const GizmoAction *gizmo_action(const Gizmo *gizmo, int type) {
    int i;
    for (i = 0; gizmo && i < gizmo->action_count; i++) {
        if (gizmo->actions[i].type == type) return &gizmo->actions[i];
    }
    return 0;
}

const Gizmo *menu_named_gizmo(const Page *page, const char *name) {
    int i;
    if (!page || !name || !name[0]) return 0;
    for (i = 0; i < page->gizmo_count; i++) {
        if (str_eq(page->gizmos[i].name, name)) return &page->gizmos[i];
    }
    return 0;
}

static void read_attribute(Menu *menu, const OscNode *node) {
    Attribute attr;
    const OscNode *frame;
    int size[4];
    if (menu->attribute_count == menu->attribute_cap) {
        menu->attribute_cap = menu->attribute_cap ? menu->attribute_cap * 2 : 32;
        menu->attributes = xrealloc(menu->attributes, (size_t)menu->attribute_cap * sizeof(Attribute));
    }
    memset(&attr, 0, sizeof(attr));
    str_copy(attr.name, sizeof(attr.name), node->value);
    read_sounds(node, attr.sounds);
    if (osc_tuple(osc_prop(node, "Size"), size, 4) >= 2) {
        attr.w = size[0];
        attr.h = size[1];
    }
    for (frame = node->child; frame; frame = frame->next) {
        int box[4];
        const char *surface;
        if (str_eq(frame->key, "Offset_Pair") && attr.offset_count < ATTR_OFFSETS) {
            int pair[2] = {0, 0};
            osc_tuple(frame->value, pair, 2);
            attr.offsets[attr.offset_count][0] = pair[0];
            attr.offsets[attr.offset_count][1] = pair[1];
            attr.offset_count++;
            continue;
        }
        if (strncmp(frame->key, "Font", 4) == 0 && frame->key[4] >= '1' && frame->key[4] <= '4' && !frame->key[5]) {
            str_copy(attr.fonts[frame->key[4] - '1'], sizeof(attr.fonts[0]), frame->value);
            continue;
        }
        if (!str_eq(frame->key, "Frame") || attr.frame_count >= ATTR_FRAMES) {
            continue;
        }
        surface = osc_prop(frame, "Surface");
        if (!surface || osc_tuple(osc_prop(frame, "Pos-w-h"), box, 4) < 4) {
            continue;
        }
        str_copy(attr.frames[attr.frame_count].surface, MENU_NAME, surface);
        attr.frames[attr.frame_count].x = box[0];
        attr.frames[attr.frame_count].y = box[1];
        attr.frames[attr.frame_count].w = box[2];
        attr.frames[attr.frame_count].h = box[3];
        attr.frames[attr.frame_count].sub_count = 0;
        {
            const char *delta = osc_prop(frame, "AnimDelta"), *rule = osc_prop(frame, "AnimRule");
            attr.frames[attr.frame_count].anim_delta = delta ? (float)atof(delta) : 0.0f;
            attr.frames[attr.frame_count].anim_rule = rule ? atoi(rule) : 0;
        }
        {
            const OscNode *sub;
            for (sub = frame->child; sub; sub = sub->next) {
                if (str_eq(sub->key, "SubAnimFrame")) {
                    attr.frames[attr.frame_count].sub_count++;
                }
            }
        }
        attr.frame_count++;
    }
    if (attr.w == 0 && attr.frame_count) {
        attr.w = attr.frames[0].w;
        attr.h = attr.frames[0].h;
    }
    menu->attributes[menu->attribute_count++] = attr;
}

static void collect_tabs(const OscNode *node, Tab *out, int *count) {
    const OscNode *child;
    for (child = node->child; child; child = child->next) {
        char label[40];
        const OscNode *item;
        if (!str_eq(child->key, "Tab") || !child->value) {
            continue;
        }
        str_copy(label, sizeof(label), child->value);
        str_trim(label);
        if (label[0] && *count < 8) {
            Tab *tab = &out[*count];
            memset(tab, 0, sizeof(*tab));
            /* The name as written ("  PLAYER"): the dictionary's key at each draw (sub_504850). */
            str_copy(tab->label, sizeof(tab->label), child->value);
            for (item = child->child; item; item = item->next) {
                if (str_eq(item->key, "Do page") && item->value) {
                    str_copy(tab->do_page, sizeof(tab->do_page), item->value);
                } else if (str_eq(item->key, "Run Code") && item->value) {
                    str_copy(tab->run_code, sizeof(tab->run_code), item->value);
                }
            }
            (*count)++;
        }
        collect_tabs(child, out, count);
    }
}

static void read_navbar(const OscNode *gizmo, Navbar *navbar) {
    const OscNode *custom = osc_child(gizmo, "CUSTOMDATA");
    const OscNode *root;
    const OscNode *branch;
    int pos[4];
    int index = 1;
    memset(navbar, 0, sizeof(*navbar));
    if (!custom) {
        return;
    }
    if (osc_tuple(osc_prop(gizmo, "Position"), pos, 4) >= 2) {
        navbar->x = pos[0];
        navbar->y = pos[1];
    }
    if (osc_tuple(osc_prop(gizmo, "Width_Height"), pos, 4) >= 2) {
        navbar->w = pos[0];
        navbar->h = pos[1];
    }
    navbar->tab_w = custom && osc_prop(custom, "TabWidth") ? atoi(osc_prop(custom, "TabWidth")) : 165;
    navbar->tab_h = custom && osc_prop(custom, "TabHeight") ? atoi(osc_prop(custom, "TabHeight")) : 30;
    navbar->tab_gap = custom && osc_prop(custom, "TabSpaceVertical") ? atoi(osc_prop(custom, "TabSpaceVertical")) : 40;
    str_copy(navbar->texture, sizeof(navbar->texture), osc_prop(custom, "Texture"));
    str_copy(navbar->attribute, sizeof(navbar->attribute), osc_prop(gizmo, "AttributeSet"));
    /* The CUSTOMDATA keys of the tabs' text (sub_50A250 reads them; defaults of the vertical navbar's constructor,
       sub_50A180: scale 1, white text, a pulse of 0.75 s). */
    navbar->tab_font_scale = osc_prop(custom, "TabFontScale") ? (float)atof(osc_prop(custom, "TabFontScale")) : 1.0f;
    navbar->tab_font_color[0] = tip_argb(osc_prop(custom, "TabFontColorNotSelected"), 0xFFFFFFFFu);
    navbar->tab_font_color[1] = tip_argb(osc_prop(custom, "TabFontColorSelected"), 0xFFFFFFFFu);
    navbar->tab_font_color[2] = tip_argb(osc_prop(custom, "TabFontColorRollover"), 0xFFFFFFFFu);
    navbar->tab_font_color[3] = tip_argb(osc_prop(custom, "TabFontColorDisable"), 0xFFFFFFFFu);
    navbar->pulse_time = osc_prop(custom, "RolloverPulseTime") ? (float)atof(osc_prop(custom, "RolloverPulseTime")) : 0.75f;
    root = osc_child(custom, "Tab");
    if (!root) {
        return;
    }
    for (branch = root->child; branch && index <= 3; branch = branch->next) {
        int offset[2] = {0, 0};
        if (!str_eq(branch->key, "Tab")) {
            continue;
        }
        str_copy(navbar->friend_name[index], MENU_NAME, osc_prop(branch, "Friend"));
        str_copy(navbar->branch_label[index], sizeof(navbar->branch_label[index]), branch->value ? branch->value : "");
        osc_tuple(osc_prop(branch, "FriendPos"), offset, 2);
        navbar->friend_dx[index] = offset[0];
        navbar->friend_dy[index] = offset[1];
        collect_tabs(branch, navbar->branches[index], &navbar->branch_count[index]);
        index++;
    }
}

static void read_page(Menu *menu, const OscNode *node, Page *page) {
    int box[4];
    const OscNode *child;
    memset(page, 0, sizeof(*page));
    str_copy(page->name, sizeof(page->name), node->value ? node->value : osc_prop(node, "Name"));
    str_copy(page->surface, sizeof(page->surface), osc_prop(node, "Surface"));
    str_copy(page->enter_target, sizeof(page->enter_target), osc_prop(node, "EnterTarget"));
    str_copy(page->esc_target, sizeof(page->esc_target), osc_prop(node, "EscTarget"));
    str_copy(page->pointer, sizeof(page->pointer), prop_nocase(node, "PAGE_POINTER"));
    if (osc_tuple(osc_prop(node, "Pos-w-h"), box, 4) >= 4) {
        page->x = box[0];
        page->y = box[1];
        page->w = box[2];
        page->h = box[3];
    } else {
        page->w = 800;
        page->h = 600;
    }
    for (child = node->child; child; child = child->next) {
        Gizmo gizmo;
        if (!str_eq(child->key, "Gizmo")) {
            continue;
        }
        read_gizmo(menu, child, &gizmo);
        /* Positions are relative to the page's origin: the popups at (188,277) put their full-screen overlay at
           (-188,-277) and their text around the screen's centre. */
        gizmo.x += page->x;
        gizmo.y += page->y;
        push_gizmo(&page->gizmos, &page->gizmo_count, &page->gizmo_cap, &gizmo);
    }
}

static void read_layer(Menu *menu, const OscNode *node) {
    Layer *layer;
    const OscNode *child;
    int p;
    if (menu->layer_count >= 16) {
        return;
    }
    layer = &menu->layers[menu->layer_count++];
    memset(layer, 0, sizeof(*layer));
    str_copy(layer->name, sizeof(layer->name), osc_prop(node, "Name"));
    /* Layer="Modal" (POPUPS) or "Normal". */
    layer->modal = node->value && str_eq(node->value, "Modal");
    for (child = node->child; child; child = child->next) {
        if (str_eq(child->key, "Gizmo") && str_eq(child->value, "APP_NAVBAR_VERTICAL")) {
            read_navbar(child, &layer->navbar);
            layer->has_navbar = 1;
        } else if (str_eq(child->key, "Gizmo")) {
            Gizmo gizmo;
            read_gizmo(menu, child, &gizmo);
            push_gizmo(&layer->gizmos, &layer->gizmo_count, &layer->gizmo_cap, &gizmo);
        } else if (str_eq(child->key, "Page")) {
            Page page;
            read_page(menu, child, &page);
            push_page(layer, &page);
        }
    }
    for (p = 0; p < layer->page_count; p++) {
        layer->pages[p].modal = layer->modal;
    }
}

static void read_font(FontDef *font, const OscNode *node) {
    int argb[4] = {255, 255, 255, 255};
    const char *scale = osc_prop(node, "Scale");
    memset(font, 0, sizeof(*font));
    str_copy(font->name, sizeof(font->name), node->value);
    str_copy(font->file, sizeof(font->file), osc_prop(node, "File"));
    osc_tuple(osc_prop(node, "ColorARGB"), argb, 4);
    font->color = ((unsigned)argb[0] << 24) | ((unsigned)argb[3] << 16) | ((unsigned)argb[2] << 8) | (unsigned)argb[1];
    font->scale = 1.0f;
    if (scale) {
        while (*scale == '(' || *scale == ' ') scale++;
        font->scale = (float)atof(scale);
        if (font->scale <= 0.05f) font->scale = 1.0f;
    }
}

const FontDef *menu_font(const Menu *menu, const char *name) {
    int i;
    if (!name || !name[0]) {
        return 0;
    }
    for (i = 0; i < menu->font_count; i++) {
        if (strcasecmp(menu->fonts[i].name, name) == 0) {
            return &menu->fonts[i];
        }
    }
    return 0;
}

static void inherit_sounds(const Menu *menu, Gizmo *items, int count) {
    int i, s;
    for (i = 0; i < count; i++) {
        const Attribute *attr = menu_attribute(menu, items[i].attribute);
        for (s = 0; attr && s < GIZMO_SOUNDS; s++) {
            if (!items[i].sounds[s][0]) {
                str_copy(items[i].sounds[s], GIZMO_SOUND_NAME, attr->sounds[s]);
            }
        }
    }
}

/* A widget with its own Offset keys reads them before its set's pairs (sub_4FD0C0: the own pair k while k is below
   their count, else the set's pair k): a copy of the set with those pairs over its first ones, at the end of the list
   (menu_attribute finds the set itself by its name first). */
static void own_offsets(Menu *menu, Gizmo *items, int count) {
    int i, k;
    for (i = 0; i < count; i++) {
        Gizmo *g = &items[i];
        const Attribute *base;
        const OwnOffsets *own;
        Attribute merged;
        if (g->attr_own >= 0 || -g->attr_own > menu->own_count) continue;
        own = &menu->own[-g->attr_own - 1];
        base = menu_attribute(menu, g->attribute);
        if (base) {
            merged = *base;
        } else {
            memset(&merged, 0, sizeof(merged));
            str_copy(merged.name, sizeof(merged.name), g->attribute);
        }
        for (k = 0; k < own->count; k++) {
            merged.offsets[k][0] = own->pairs[k][0];
            merged.offsets[k][1] = own->pairs[k][1];
        }
        if (merged.offset_count < own->count) merged.offset_count = own->count;
        if (menu->attribute_count == menu->attribute_cap) {
            menu->attribute_cap = menu->attribute_cap ? menu->attribute_cap * 2 : 32;
            menu->attributes = xrealloc(menu->attributes, (size_t)menu->attribute_cap * sizeof(Attribute));
        }
        menu->attributes[menu->attribute_count++] = merged;
        g->attr_own = menu->attribute_count;
    }
}

const Attribute *menu_gizmo_attribute(const Menu *menu, const Gizmo *gizmo) {
    if (!menu || !gizmo) return 0;
    if (gizmo->attr_own > 0 && gizmo->attr_own <= menu->attribute_count) return &menu->attributes[gizmo->attr_own - 1];
    return menu_attribute(menu, gizmo->attribute);
}

int menu_load(Menu *menu, const char *text) {
    OscNode *root = osc_parse(text);
    OscNode *node;
    int i, p;
    memset(menu, 0, sizeof(*menu));
    str_copy(menu->start_page, sizeof(menu->start_page), "MAIN MENU");
    for (node = root; node; node = node->next) {
        if (str_eq(node->key, "Source_MAS") && node->value && menu->source_count < 8) {
            str_copy(menu->source_mas[menu->source_count++], 64, node->value);
        } else if (str_eq(node->key, "DoPage") && node->value) {
            str_copy(menu->start_page, sizeof(menu->start_page), node->value);
        } else if (str_eq(node->key, "AttributeSet") && node->value) {
            read_attribute(menu, node);
        } else if (str_eq(node->key, "SystemFont") && node->value) {
            str_copy(menu->system_font, sizeof(menu->system_font), node->value);
        } else if (str_eq(node->key, "OptionsFont") && node->value && menu->font_count < 48) {
            read_font(&menu->fonts[menu->font_count++], node);
        } else if (str_eq(node->key, "Layer")) {
            read_layer(menu, node);
        }
    }
    osc_free(root);
    for (i = 0; i < menu->layer_count; i++) {
        inherit_sounds(menu, menu->layers[i].gizmos, menu->layers[i].gizmo_count);
        own_offsets(menu, menu->layers[i].gizmos, menu->layers[i].gizmo_count);
        for (p = 0; p < menu->layers[i].page_count; p++) {
            inherit_sounds(menu, menu->layers[i].pages[p].gizmos, menu->layers[i].pages[p].gizmo_count);
            own_offsets(menu, menu->layers[i].pages[p].gizmos, menu->layers[i].pages[p].gizmo_count);
        }
    }
    free(menu->own);
    menu->own = 0;
    menu->own_count = menu->own_cap = 0;
    for (i = 0; i < menu->layer_count; i++) {
        for (p = 0; p < menu->layers[i].page_count; p++) {
            /* A PAGE_POINTER page takes the widgets of the page of that name (the last one of the menus' order,
               sub_511950): the game draws, updates and searches those in its place (sub_5122F0). */
            Page *page = &menu->layers[i].pages[p], *target = 0;
            int j, q;
            if (!page->pointer[0]) continue;
            for (j = 0; j < menu->layer_count; j++) {
                for (q = 0; q < menu->layers[j].page_count; q++) {
                    if (strcasecmp(menu->layers[j].pages[q].name, page->pointer) == 0) target = &menu->layers[j].pages[q];
                }
            }
            if (!target || target == page || target->gizmo_cap < 0) continue;
            free(page->gizmos);
            page->gizmos = target->gizmos;
            page->gizmo_count = target->gizmo_count;
            page->gizmo_cap = -1;
        }
    }
    return menu->layer_count > 0;
}

void menu_free(Menu *menu) {
    int i, p;
    free(menu->attributes);
    free(menu->tips);
    for (i = 0; i < menu->layer_count; i++) {
        free(menu->layers[i].gizmos);
        for (p = 0; p < menu->layers[i].page_count; p++) {
            if (menu->layers[i].pages[p].gizmo_cap >= 0) free(menu->layers[i].pages[p].gizmos);
        }
        free(menu->layers[i].pages);
    }
    memset(menu, 0, sizeof(*menu));
}

const Attribute *menu_attribute(const Menu *menu, const char *name) {
    int i;
    if (!name || !name[0]) {
        return 0;
    }
    for (i = 0; i < menu->attribute_count; i++) {
        if (str_eq(menu->attributes[i].name, name)) {
            return &menu->attributes[i];
        }
    }
    return 0;
}

int menu_find_page(const Menu *menu, const char *page_name, int *layer_index, int *page_index) {
    int i, p;
    for (i = 0; i < menu->layer_count; i++) {
        for (p = 0; p < menu->layers[i].page_count; p++) {
            if (str_eq(menu->layers[i].pages[p].name, page_name)) {
                *layer_index = i;
                *page_index = p;
                return 1;
            }
        }
    }
    return 0;
}
