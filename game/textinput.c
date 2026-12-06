/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "textinput.h"

#include "common.h"
#include "glview.h"
#include "plat.h"
#include "uikeys.h"
#include "ui.h"

#include <ctype.h>

/* ---- the boxes' texts ---- */

#define BOXES 24

static struct {
    char kind[80];
    char text[TEXTINPUT_LEN];
} g_box[BOXES];
static int g_box_n;

static int box_index(const char *kind, int add) {
    int i;
    for (i = 0; i < g_box_n; i++) {
        if (str_eq(g_box[i].kind, kind)) return i;
    }
    if (!add || g_box_n == BOXES) return -1;
    str_copy(g_box[g_box_n].kind, sizeof(g_box[0].kind), kind);
    g_box[g_box_n].text[0] = 0;
    return g_box_n++;
}

const char *textinput_text(const char *kind) {
    int i = kind ? box_index(kind, 0) : -1;
    return i >= 0 ? g_box[i].text : "";
}

void textinput_set(const char *kind, const char *text) {
    int i = kind ? box_index(kind, 1) : -1;
    if (i >= 0) str_copy(g_box[i].text, sizeof(g_box[i].text), text ? text : "");
}

/* ---- typing ---- */

/* MODE_KEYS: the game's keyboard types into the box (the PC); MODE_IME: the system dialog; MODE_PORT: the port's. */
enum { MODE_NONE, MODE_IME, MODE_PORT, MODE_KEYS };

/* The game's settings of each box (sub_4C36B0, sub_4C36F0, sub_4C3660; spec_interface_restante 3.4): the filter's mode
   (0 any code 32-252; 1 file names: no \ / : . and no space first; 2 digits, letters, '.' and ':'), the capacity in
   bytes (capacity - 1 characters kept), the width reference (n times "W" in the box's font, 0 none). Another box:
   mode 0, 256. The bytes are the game's code page 850 (its fonts and keyboard tables, spec_langue 3); a name typed
   reaches the file systems as the game's ANSI bytes, converted at their boundary (path_to_system, common.h). */
typedef struct BoxRule {
    const char *kind;
    int mode, cap, ws;
} BoxRule;
static const BoxRule k_rules[] = {
    {"TEXTINPUT_NEWCONTROLLERNAME", 1, 26, 17}, {"TEXTINPUT_NEWPROFILENAME", 1, 24, 17}, {"TEXTINPUT_MULTIGAMENAME", 0, 26, 15},
    {"TEXTINPUT_MULTIGAMEPASSWORD", 0, 15, 0},  {"TEXTINPUT_MULTI_HOST_IP_ADDRESS", 2, 32, 0}, {"TEXTINPUT_MULTI_IP_MATCHMAKER", 2, 32, 0},
    {"TEXTINPUT_MULTI_RC_EMAIL", 0, 256, 0},    {"TEXTINPUT_MULTI_RC_PASSWORD", 0, 256, 0}, {"TEXTINPUT_MULTI_CHATINPUT", 0, 126, 0},
    {"TEXTINPUT_MULTI_LOBBYCHATINPUT", 0, 126, 0}, {"TEXTINPUT_MULTI_ADDFRIEND", 0, 24, 0}, {"TEXTINPUT_GARAGE_SAVEFILE", 1, 30, 19},
    {"TEXTINPUT_RENAMEREPLAY", 1, 32, 0},       {"TEXTINPUT_SERVERMOTD", 0, 96, 0},        {"TEXTINPUT_BIRTHDATE", 1, 256, 0},
    {"TEXTINPUT_LOCATION", 1, 256, 0},
    /* The replay studio's Save As (sub_50CB10: 251 characters, 30 "W" wide; a box of the base class: any code). */
    {"APP_RF_SAVEAS_TEXT", 0, 252, 30},
};
static BoxRule g_rule = {"", 0, 256, 0};
static char g_font[64];

static void rule_of(const char *kind) {
    size_t i;
    g_rule.mode = 0;
    g_rule.cap = 256;
    g_rule.ws = 0;
    if (strncmp(kind, "TEXTINPUT_QUICKCHAT_", 20) == 0) g_rule.cap = 126;
    for (i = 0; i < sizeof(k_rules) / sizeof(k_rules[0]); i++) {
        if (str_eq(k_rules[i].kind, kind)) g_rule = k_rules[i];
    }
}

void textinput_box_font(const char *font) {
    str_copy(g_font, sizeof(g_font), font ? font : "");
}

/* The width limit (sub_513470): the text measured in the box's font no wider than n "W". */
static int fits_width(const char *text) {
    char ref[64];
    int i;
    if (g_rule.ws <= 0 || !g_font[0]) return 1;
    for (i = 0; i < g_rule.ws && i < (int)sizeof(ref) - 1; i++) ref[i] = 'W';
    ref[i] = 0;
    return ui_text_width(g_font, text) <= ui_text_width(g_font, ref);
}

static int g_mode;
static int g_done;
static char g_kind[80];
static char g_edit[TEXTINPUT_LEN];
static int g_port_only = -1; /* "noime" in vita3k.txt: the port keyboard always */
static int g_open_count;     /* keyboards opened (textinput_cancel asks the system's dialog once each) */

static int keep_char(int c) {
    if (c < 32 || c > 252) return 0;
    if (g_rule.mode == 1 && strchr("\\/:.", c)) return 0;
    /* The C locale's digits and letters (ASCII). */
    if (g_rule.mode == 2 && !(c < 128 && isalnum(c)) && c != '.' && c != ':') return 0;
    return 1;
}

/* A character typed (sub_4FEBF0): kept by the filter, a space not first in mode 1, while the text is shorter than
   capacity - 1 and still fits the width. */
static int type_char(char *edit, size_t cap, int c) {
    size_t n = strlen(edit);
    if (!keep_char(c) || (g_rule.mode == 1 && c == ' ' && n == 0)) return 0;
    if ((int)n >= g_rule.cap - 1 || n + 1 >= cap) return 0;
    edit[n] = (char)c;
    edit[n + 1] = 0;
    if (!fits_width(edit)) {
        edit[n] = 0;
        return 0;
    }
    return 1;
}

static void take_text(void) {
    char out[TEXTINPUT_LEN];
    size_t n = 0, i;
    /* A text from the system's keyboard: the box's filter and capacity (the text set is cut at the first refused
       character, sub_4FED00; the port drops it and goes on). */
    for (i = 0; g_edit[i] && n + 1 < sizeof(out) && (int)n < g_rule.cap - 1; i++) {
        if (keep_char((unsigned char)g_edit[i]) && !(g_rule.mode == 1 && g_edit[i] == ' ' && n == 0)) out[n++] = g_edit[i];
    }
    out[n] = 0;
    textinput_set(g_kind, out);
}

/* A box's own action at Enter (the session's chat: its line sent, the box emptied; sub_4C3BB0): 1 when the box keeps
   the keyboard (the game's chat boxes keep it, spec_interface_restante 3.4). */
static int (*g_enter_hook)(const char *kind, const char *text);

void textinput_set_enter_hook(int (*hook)(const char *kind, const char *text)) {
    g_enter_hook = hook;
}

static int enter_action(const char *kind, const char *text) {
    char line[TEXTINPUT_LEN];
    str_copy(line, sizeof(line), text);
    if (!g_enter_hook || !g_enter_hook(kind, line)) return 0;
    textinput_set(kind, "");
    return 1;
}

int textinput_press_enter(const char *kind) {
    return enter_action(kind, textinput_text(kind));
}

static void finish(int done) {
    if (done == TEXTINPUT_DONE_ENTER) {
        take_text();
        enter_action(g_kind, textinput_text(g_kind));
    }
    g_done = done;
    g_mode = MODE_NONE;
    g_kind[0] = 0;
}

/* The game's box: its text is the box's own as it is typed (the menus draw it, a page handler may read it). */
static void keys_live(void) {
    char out[TEXTINPUT_LEN];
    size_t n = 0, i;
    for (i = 0; g_edit[i] && n + 1 < sizeof(out); i++) {
        if (keep_char((unsigned char)g_edit[i])) out[n++] = g_edit[i];
    }
    out[n] = 0;
    textinput_set(g_kind, out);
}

/* The game's box gives the keyboard back: its text kept, no done state (nothing presses the page's EnterTarget). */
static void keys_end(void) {
    take_text();
    g_mode = MODE_NONE;
    g_kind[0] = 0;
}

static int port_only(void) {
    if (g_port_only < 0) {
        const char *text = plat_emulator_words();
        g_port_only = text && strstr(text, "noime") != 0;
    }
    return g_port_only;
}

/* The system's keyboard (plat.h), the text being edited in it. */
static int ime_start(void) {
    if (!plat_text_start("rFactor", g_edit, TEXTINPUT_LEN - 1)) return 0;
    glview_common_dialog(1);
    return 1;
}

static void ime_frame(void) {
    int got = plat_text_poll(g_edit, sizeof(g_edit));
    if (got == PLAT_TEXT_RUNNING) return;
    /* PLAT_TEXT_GONE: the dialog went away without a result, as cancelled. */
    glview_common_dialog(0);
    finish(got == PLAT_TEXT_ENTER ? TEXTINPUT_DONE_ENTER : TEXTINPUT_DONE_CANCEL);
}

void textinput_port_keyboard(int on) {
    g_port_only = on ? 1 : -1;
}

/* The box's text set back at the press (sub_4FEE60, spec_interface_restante 3.1, 3.4): to the initial copy the game keeps
   only for a text set by sub_4FEDE0, which no box of the single player modes is (the multiplayer game's name is): the
   box is emptied; RC_EMAIL, RC_PASSWORD and RENAMEREPLAY keep their text (the cursor at its end). Only with the game's
   keyboard: with the system's or the port's (the Vita's finger) the reset would clear the text before the keyboard
   opens on it (spec 3.4, the port's choice, ~Touch Gestures). */
static int resets_at_press(const char *kind) {
    return !str_eq(kind, "TEXTINPUT_MULTI_RC_EMAIL") && !str_eq(kind, "TEXTINPUT_MULTI_RC_PASSWORD") && !str_eq(kind, "TEXTINPUT_RENAMEREPLAY");
}

int textinput_open(const char *kind) {
    if (g_mode != MODE_NONE || !kind || !kind[0]) return 0;
    str_copy(g_kind, sizeof(g_kind), kind);
    str_copy(g_edit, sizeof(g_edit), textinput_text(kind));
    rule_of(kind);
    g_done = 0;
    g_open_count++;
    if (!port_only() && plat_keyboard_language()) {
        g_mode = MODE_KEYS;
        if (resets_at_press(kind)) {
            g_edit[0] = 0;
            textinput_set(kind, "");
        }
    } else {
        g_mode = !port_only() && ime_start() ? MODE_IME : MODE_PORT;
    }
    return 1;
}

int textinput_active(void) {
    return g_mode != MODE_NONE;
}

int textinput_modal(void) {
    return g_mode == MODE_IME || g_mode == MODE_PORT;
}

int textinput_keys_mode(void) {
    return g_mode == MODE_KEYS;
}

void textinput_blur(void) {
    if (g_mode == MODE_KEYS) keys_end();
}

void textinput_cancel(void) {
    static int asked; /* the system's dialog asked to close: once (it closes over a few frames) */
    if (g_mode == MODE_KEYS) {
        keys_end();
    } else if (g_mode == MODE_PORT) {
        finish(TEXTINPUT_DONE_CANCEL);
    } else if (g_mode == MODE_IME) {
        if (asked != g_open_count) plat_text_cancel();
        asked = g_open_count;
    }
}

/* The game's text box and its keys (sub_502C10 as a landmark, spec_pc_video 9.8.8), each code as queued, modifiers
   included (Shift+Tab is no Tab): Escape (1) empties the text then ends as Enter; Backspace (14) deletes the last
   character; Tab (15) asks for the page's next box, the rest of the frame's keys still typing into this one; Enter (28)
   ends the typing; the keypad's *, - and + (55, 74, 78) type nothing; any other key types its character while the box
   has room and the game's filter takes it (uikeys_char, keep_char). */
int textinput_keys(const UiKeys *keys) {
    int i, tab = 0;
    if (g_mode != MODE_KEYS) return 0;
    for (i = 0; i < keys->n && g_mode == MODE_KEYS; i++) {
        unsigned code = keys->code[i];
        size_t n = strlen(g_edit);
        if (code == 28 && enter_action(g_kind, g_edit)) {
            /* A box that keeps the keyboard after its action (the chat): emptied, still typing. */
            g_edit[0] = 0;
        } else if (code == 1 || code == 28) {
            if (code == 1) g_edit[0] = 0;
            keys_end();
        } else if (code == 14) {
            if (n > 0) g_edit[n - 1] = 0;
            keys_live();
        } else if (code == 15) {
            tab = 1;
        } else if (code != 55 && code != 74 && code != 78) {
            int c = uikeys_char(code);
            if (c && type_char(g_edit, sizeof(g_edit), c)) keys_live();
        }
    }
    return tab && g_mode == MODE_KEYS ? TEXTINPUT_TAB : 0;
}

const char *textinput_kind(void) {
    return g_kind;
}

int textinput_take_done(void) {
    int done = g_done;
    g_done = 0;
    return done;
}

/* ---- the port keyboard: 13 columns, five rows of characters and a row of commands ---- */

static const char *const k_rows[5] = {"ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "abcdefghijklm", "nopqrstuvwxyz", "0123456789-_."};
enum { KEY_SPACE = -1, KEY_DEL = -2, KEY_CANCEL = -3, KEY_ENTER = -4 };
static const struct {
    const char *label;
    int key, col, span;
} k_commands[4] = {{"SPACE", KEY_SPACE, 0, 4}, {"DEL", KEY_DEL, 4, 3}, {"CANCEL", KEY_CANCEL, 7, 3}, {"ENTER", KEY_ENTER, 10, 3}};

#define KB_COLS 13
#define KB_ROWS 6
#define KB_X 140
#define KB_Y 250
#define KB_CELL_W 40
#define KB_CELL_H 32
static int g_row, g_col;

static int key_at(int row, int col, int *x, int *w) {
    int i;
    if (row < 5) {
        if (x) *x = KB_X + col * KB_CELL_W;
        if (w) *w = KB_CELL_W - 4;
        return (unsigned char)k_rows[row][col];
    }
    for (i = 0; i < 4; i++) {
        if (col >= k_commands[i].col && col < k_commands[i].col + k_commands[i].span) {
            if (x) *x = KB_X + k_commands[i].col * KB_CELL_W;
            if (w) *w = k_commands[i].span * KB_CELL_W - 4;
            return k_commands[i].key;
        }
    }
    return 0;
}

static void type_key(int key) {
    size_t n = strlen(g_edit);
    if (key == KEY_ENTER) {
        finish(TEXTINPUT_DONE_ENTER);
    } else if (key == KEY_CANCEL) {
        finish(TEXTINPUT_DONE_CANCEL);
    } else if (key == KEY_DEL) {
        if (n > 0) g_edit[n - 1] = 0;
    } else {
        type_char(g_edit, sizeof(g_edit), key == KEY_SPACE ? ' ' : key);
    }
}

void textinput_frame(unsigned pressed, int tap, int x, int y) {
    if (g_mode == MODE_KEYS) return;
    if (g_mode == MODE_IME) {
        ime_frame();
        return;
    }
    if (g_mode != MODE_PORT) return;
    if (pressed & PLAT_BTN_UP) g_row = (g_row + KB_ROWS - 1) % KB_ROWS;
    if (pressed & PLAT_BTN_DOWN) g_row = (g_row + 1) % KB_ROWS;
    if ((pressed & (PLAT_BTN_LEFT | PLAT_BTN_RIGHT)) && g_row == 5) {
        /* The commands span several columns: left / right go from one command to the next. */
        int i, cur = 0;
        for (i = 0; i < 4; i++) {
            if (g_col >= k_commands[i].col && g_col < k_commands[i].col + k_commands[i].span) cur = i;
        }
        cur = (cur + ((pressed & PLAT_BTN_RIGHT) ? 1 : 3)) % 4;
        g_col = k_commands[cur].col;
    } else if (pressed & PLAT_BTN_LEFT) {
        g_col = (g_col + KB_COLS - 1) % KB_COLS;
    } else if (pressed & PLAT_BTN_RIGHT) {
        g_col = (g_col + 1) % KB_COLS;
    }
    if (tap && y >= KB_Y && y < KB_Y + KB_ROWS * KB_CELL_H && x >= KB_X && x < KB_X + KB_COLS * KB_CELL_W) {
        g_row = (y - KB_Y) / KB_CELL_H;
        g_col = (x - KB_X) / KB_CELL_W;
        type_key(key_at(g_row, g_col, 0, 0));
        return;
    }
    if (pressed & PLAT_BTN_CROSS) type_key(key_at(g_row, g_col, 0, 0));
    else if (pressed & PLAT_BTN_SQUARE) type_key(KEY_DEL);
    else if (pressed & PLAT_BTN_TRIANGLE) type_key(KEY_SPACE);
    else if (pressed & PLAT_BTN_START) type_key(KEY_ENTER);
    else if (pressed & PLAT_BTN_CIRCLE) type_key(KEY_CANCEL);
}

void textinput_draw(void) {
    char line[TEXTINPUT_LEN + 2];
    int r, c, i;
    if (g_mode != MODE_PORT) return;
    ui_rect(KB_X - 12, KB_Y - 52, KB_COLS * KB_CELL_W + 20, KB_ROWS * KB_CELL_H + 62, RGBA8(0, 0, 0, 225));
    ui_rect(KB_X, KB_Y - 42, KB_COLS * KB_CELL_W - 4, 30, RGBA8(40, 40, 40, 255));
    snprintf(line, sizeof(line), "%s_", g_edit);
    ui_text_box("12fonttest", KB_X + 8, KB_Y - 42, KB_COLS * KB_CELL_W - 20, 30, 'l', RGBA8(255, 255, 255, 255), line);
    for (r = 0; r < KB_ROWS; r++) {
        for (c = 0; c < KB_COLS; c++) {
            int x, w, key = key_at(r, c, &x, &w), lit;
            char label[8];
            const char *text = label;
            if (r == 5 && x != KB_X + c * KB_CELL_W) continue; /* drawn from its first column */
            lit = r == g_row && key == key_at(g_row, g_col, 0, 0);
            ui_rect(x, KB_Y + r * KB_CELL_H, w, KB_CELL_H - 4, lit ? RGBA8(255, 170, 40, 255) : RGBA8(70, 70, 70, 255));
            if (key > 0) {
                label[0] = (char)key;
                label[1] = 0;
            } else {
                for (i = 0; i < 4; i++) {
                    if (k_commands[i].key == key) text = k_commands[i].label;
                }
            }
            ui_text_box("12fonttest", x, KB_Y + r * KB_CELL_H, w, KB_CELL_H - 4, 'c', lit ? RGBA8(0, 0, 0, 255) : RGBA8(255, 255, 255, 255),
                        text);
        }
    }
}
