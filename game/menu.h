/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "osc.h"

#define MENU_NAME 80

typedef struct FrameInfo {
    char surface[MENU_NAME];
    int x, y, w, h;
    /* SubAnimFrame count; their surfaces are the base name with the last two digits counting up. */
    int sub_count;
    /* AnimDelta (seconds a sub-frame lasts, 0 without) and AnimRule (0: played once, the last kept; 1: looped). */
    float anim_delta;
    int anim_rule;
} FrameInfo;

#define ATTR_FRAMES 16
#define ATTR_OFFSETS 8

/* Sound_Click / Sound_Focus / Sound_Release: wav names under the OptionsSounds folder (UIData\UISounds). */
enum { GIZMO_SOUND_CLICK, GIZMO_SOUND_FOCUS, GIZMO_SOUND_RELEASE, GIZMO_SOUNDS };
#define GIZMO_SOUND_NAME 32

/* Offset_Pair meaning depends on the widget: spinners give arrow split / value / label / arrow start,
   select boxes give scrollbar and text rectangles as corner pairs. */
typedef struct Attribute {
    char name[MENU_NAME];
    int w, h;
    FrameInfo frames[ATTR_FRAMES];
    int frame_count;
    char fonts[4][48];
    int offsets[ATTR_OFFSETS][2];
    int offset_count;
    char sounds[GIZMO_SOUNDS][GIZMO_SOUND_NAME];
} Attribute;

typedef struct FontDef {
    char name[48];
    char file[48];
    unsigned color;
    float scale;
} FontDef;

/* One entry of a gizmo's Actions block, kept in the OSC's order (spec_menus_seance_options 1.2, 1.6):
   Do_Page (open that page), Run_Code (a code of the exe's table), Do_Last_Page (back one page; two entries go back
   two pages) and SimulateClick (press the gizmo of that Name on the page just opened: focus of a text box).
   The "SOUND - ..." codes and the navbar's "Select Menu One/Two/Three" are not kept here (sounds, Gizmo.branch). */
enum { GIZMO_DO_PAGE = 1, GIZMO_RUN_CODE, GIZMO_LAST_PAGE, GIZMO_SIMULATE_CLICK };
#define GIZMO_ACTIONS 4 /* UI.OSC has two at most */
/* When the block runs (its Actions="..." value, read without case as the game reads it; spec_pc_video 9.8.2): at the
   press (Click), at a release over the gizmo (Release), at the hover's start or end (Focus, LostFocus, none in UI.OSC);
   another name is read and never run by the game. The game's mouse (~Touch Gestures off) follows it; the finger runs
   every block at the press. */
enum { GIZMO_ON_OTHER, GIZMO_ON_CLICK, GIZMO_ON_RELEASE, GIZMO_ON_FOCUS, GIZMO_ON_LOSTFOCUS };

/* A widget's tooltip keys beyond TOOLTIP (spec_interface_restante 4.1; read without case, sub_50E980): lines 2 and 3 and
   the floating bubble's style. Kept apart, only for a widget that gives one of them (none in the installed OSCs). */
typedef struct TipStyle {
    char line2[96], line3[96]; /* TOOLTIP2, TOOLTIP3 */
    unsigned bg;               /* ToolTipBGColorARGB (a, r, g, b), RGBA8; default black */
    char bg_map[48];           /* ToolTipBGMap in uibttn.mas, "" for none; default ToolTip_bg_01.tga */
    int just;                  /* ToolTipTextJustification (0 left, 1 right, 2 centred; 3-5 bottom, 6-8 middle) */
    char font[48];             /* ToolTipFont: read and kept, the bubble has its own (FTIM14BLKOUTLINED) */
    float scale[2];            /* ToolTipFontScale; default 1.2, 1.2 */
    unsigned color;            /* ToolTipFontColorARGB, RGBA8; default white */
} TipStyle;

typedef struct GizmoAction {
    int type;
    int trigger; /* GIZMO_ON_* */
    char value[MENU_NAME];
} GizmoAction;

typedef struct Gizmo {
    char kind[MENU_NAME];
    char name[MENU_NAME];
    char attribute[MENU_NAME];
    char caption[96];
    char caption2[48];
    char caption3[48];
    char align;
    /* Menu space (800x600). On a page, Position is read from the page's origin (Pos-w-h x, y): menu_load adds it,
       so every reader sees screen positions (spec_menus_avant_piste 1.1, M). */
    int x, y, w, h;
    int branch;
    int branch_trigger; /* the GIZMO_ON_* of the block that names the branch ("Select Menu One": Release in UI.OSC) */
    GizmoAction actions[GIZMO_ACTIONS];
    int action_count;
    /* Set by nav_init: never shown nor pressed on the Vita (network and video export, nav.c). */
    int port_hidden;
    char tooltip[96];
    /* Its other tooltip keys (TOOLTIP2, TOOLTIP3, ToolTip...): 1 + their index in Menu.tips, 0 the defaults. */
    int tip;
    /* The gizmo's own keys, else those of its AttributeSet (filled in by menu_load). */
    char sounds[GIZMO_SOUNDS][GIZMO_SOUND_NAME];
    /* With its own Offset keys (read without case, in order; sub_50E980): 1 + the index in Menu.attributes of its
       AttributeSet with them over the set's first pairs (menu_gizmo_attribute), 0 without. */
    int attr_own;
} Gizmo;

typedef struct Tab {
    char label[40];
    char do_page[MENU_NAME];
    char run_code[MENU_NAME];
} Tab;

/* Top-level tabs 1..3 are drawn by their Friend gizmo, which follows the tab at FriendPos. */
typedef struct Navbar {
    int x, y;
    int w, h; /* the widget's own rectangle (Width_Height), where it takes a press before the page's widgets */
    int tab_w, tab_h, tab_gap;
    char texture[MENU_NAME];
    /* The tabs' text (sub_504850): the first font of the widget's AttributeSet at TabFontScale, in TabFontColorSelected
       (the page shown), TabFontColorRollover (under the pointer), TabFontColorNotSelected, TabFontColorDisable;
       RolloverPulseTime the period of the pointer's pulse (RGBA8). */
    char attribute[MENU_NAME];
    float tab_font_scale;
    unsigned tab_font_color[4]; /* not selected, selected, rollover, disabled */
    float pulse_time;
    Tab branches[4][8];
    int branch_count[4];
    char friend_name[4][MENU_NAME];
    /* The label of each branch's own tab (the navbar's first level: "Customize", "Control", "Connect"), 1..3. */
    char branch_label[4][40];
    int friend_dx[4], friend_dy[4];
} Navbar;

typedef struct Page {
    char name[MENU_NAME];
    char surface[MENU_NAME];
    /* Pos-w-h: the page's origin (its gizmos are placed from it) and the rectangle of its Surface. */
    int x, y, w, h;
    /* EnterTarget: Name of the gizmo the Enter key presses (the IME's Enter on the Vita), "" without. */
    char enter_target[MENU_NAME];
    /* EscTarget: the gizmo the Escape key presses (none in UI.OSC; a mod's may have one), "" without. */
    char esc_target[MENU_NAME];
    /* Page of a Layer="Modal" (POPUPS): drawn over the page it was opened from. */
    int modal;
    /* PAGE_POINTER: the page whose widgets this one shows, finds and updates (sub_5122F0; none in the installed OSC
       files), "" without. */
    char pointer[MENU_NAME];
    Gizmo *gizmos;
    int gizmo_count;
    int gizmo_cap; /* -1: the gizmos are the pointed page's */
} Page;

typedef struct Layer {
    char name[MENU_NAME];
    /* Layer="Modal" rather than "Normal". */
    int modal;
    Gizmo *gizmos;
    int gizmo_count;
    int gizmo_cap;
    Page *pages;
    int page_count;
    int page_cap;
    Navbar navbar;
    int has_navbar;
} Layer;

typedef struct Menu {
    Attribute *attributes;
    int attribute_count;
    int attribute_cap;
    Layer layers[16];
    int layer_count;
    char start_page[MENU_NAME];
    char source_mas[8][64];
    int source_count;
    FontDef fonts[48];
    int font_count;
    /* SystemFont: the menus' own font (the frame counter of Ctrl+F), "" without. */
    char system_font[48];
    /* The widgets' own tooltip styles (Gizmo.tip). */
    TipStyle *tips;
    int tip_count, tip_cap;
    /* While menu_load reads: the widgets' own Offset keys (Gizmo.attr_own -1 - k), made into attributes at its end. */
    struct OwnOffsets *own;
    int own_count, own_cap;
} Menu;

int menu_load(Menu *menu, const char *text);
void menu_free(Menu *menu);
const Attribute *menu_attribute(const Menu *menu, const char *name);
/* A widget's AttributeSet as the widget reads it: its pair k is the widget's own k-th Offset when it has more than k,
   else the set's k-th Offset_Pair (sub_4FD0C0, sub_4FD130, sub_4FD1A0); everything else is the set's. */
const Attribute *menu_gizmo_attribute(const Menu *menu, const Gizmo *gizmo);
const FontDef *menu_font(const Menu *menu, const char *name);
int menu_find_page(const Menu *menu, const char *page_name, int *layer_index, int *page_index);
/* The page's gizmo of that Name (SimulateClick, EnterTarget), 0 when absent. */
const Gizmo *menu_named_gizmo(const Page *page, const char *name);
/* First action of that type (GIZMO_DO_PAGE...), 0 without. */
const GizmoAction *gizmo_action(const Gizmo *gizmo, int type);
/* A widget's tooltip style (Gizmo.tip): its own, else the defaults. */
const TipStyle *menu_tip(const Menu *menu, int tip);
