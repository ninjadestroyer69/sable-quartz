/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "uikeys.h"

#include "lang.h"
#include "plat.h"
#include "settings.h"

#include <string.h>

/* spec_pc_entrees 4.1 (the keys' states, the queue and its modifiers), spec_pc_video 9.8.8 (who reads it). */

static unsigned char g_was[256]; /* held at the frame before */
static float g_timer[256];       /* mode 1: below 0 until the next repeat */

/* The menus' fixed modes when the page has the keyboard (the controls' table of the game, before the bindings' own:
   the port leaves the others at 0, the menus reading only Enter, Escape and Ctrl+F there). */
static int page_mode(int dik) {
    switch (dik) {
    case 12: case 13:
        return 1;
    case 14: case 26: case 27: case 29: case 42: case 54: case 55: case 56: case 71: case 72: case 73: case 75: case 76:
    case 77: case 79: case 80: case 81: case 157: case 181: case 200: case 203: case 205: case 208:
        return 2;
    default:
        return 0;
    }
}

/* Typing in a box: every key repeats, but Escape and Enter (once) and the Ctrl, Alt and Shift keys (every frame; the
   right Ctrl keeps the repeat). */
static int typing_mode(int dik) {
    switch (dik) {
    case 1: case 28:
        return 0;
    case 29: case 42: case 54: case 56: case 184:
        return 2;
    default:
        return 1;
    }
}

static int letter(int dik) {
    return (dik >= 0x10 && dik <= 0x19) || (dik >= 0x1E && dik <= 0x26) || (dik >= 0x2C && dik <= 0x32);
}

/* The queue's repeat (sub_4A5920 reads it; sub_4EEFD0 sets it from the player file's Key Repeat Rate at each frame of
   the menus without a text box holding the keyboard, sub_4EF050): the delay before the first repeat and the time
   between repeats, s. 1 (the default): 0.3 and 0.04; 2: 0.2 and 0.02; 3: 0.1 and 0 (every frame); any other: 0.4 and
   0.07 (the queue's own 0.5 and 0.1 only before the menus' first frame). */
static void repeat_times(float *delay, float *rate) {
    switch ((int)settings_value("Key Repeat Rate", 1.0f)) {
    case 1: *delay = 0.3f; *rate = 0.04f; break;
    case 2: *delay = 0.2f; *rate = 0.02f; break;
    case 3: *delay = 0.1f; *rate = 0.0f; break;
    default: *delay = 0.4f; *rate = 0.07f; break;
    }
}

void uikeys_frame(UiKeys *out, float dt, int typing) {
    unsigned char down[256];
    unsigned mods = 0;
    int k, i;
    float delay, rate;
    repeat_times(&delay, &rate);
    out->n = 0;
    plat_keys(down);
    if (down[29] || down[157]) mods |= UIKEY_CTRL;
    if (down[56] || down[184]) mods |= UIKEY_ALT;
    if (down[42] || down[54]) mods |= UIKEY_SHIFT;
    if (down[69]) mods |= UIKEY_NUMLOCK;
    for (k = 1; k < 256; k++) {
        int pressed = 0;
        if (!down[k]) {
            g_was[k] = 0;
            continue;
        }
        if (!g_was[k]) {
            /* Down this frame: pressed, the repeat a delay away. */
            pressed = 1;
            g_timer[k] = -delay;
        } else {
            int mode = typing ? typing_mode(k) : page_mode(k);
            if (mode == 2) {
                pressed = 1;
            } else if (mode == 1) {
                g_timer[k] += dt;
                if (g_timer[k] >= 0.0f) {
                    pressed = 1;
                    g_timer[k] = -rate;
                }
            }
        }
        g_was[k] = 1;
        if (pressed && out->n < UIKEYS_MAX) out->code[out->n++] = (unsigned short)(mods | (unsigned)k);
    }
    if (down[58]) {
        /* Caps Lock held (not its light) turns the Shift of the letters over. */
        for (i = 0; i < out->n; i++) {
            if (letter((int)UIKEY_CODE(out->code[i]))) out->code[i] ^= UIKEY_SHIFT;
        }
    }
}

int uikeys_has(const UiKeys *k, unsigned code) {
    int i;
    for (i = 0; i < k->n; i++) {
        if (k->code[i] == code) return 1;
    }
    return 0;
}

/* The languages the game has a table of characters for (Windows language numbers); any other types as US English. */
static int game_table(int lang) {
    static const unsigned short k_langs[] = {1030, 1031, 1034, 1035, 1036, 1038, 1040, 1043, 1044, 1046, 1050, 1053, 2055,
                                             2057, 2058, 2060, 2064, 2067, 2068, 2070, 2077, 3079, 3082, 3084, 4103, 4106,
                                             4108, 4122, 5127, 5130, 5132, 6154, 6156, 7178, 8202, 9226, 10250, 11274,
                                             12298, 13322, 14346, 15370, 16394, 17418, 18442, 19466, 20490};
    size_t i;
    for (i = 0; i < sizeof(k_langs) / sizeof(k_langs[0]); i++) {
        if (k_langs[i] == lang) return 1;
    }
    return 0;
}

/* The keys a table gives: the rows of digits and letters with their signs, the keypad's point and (out of the US
   table) the key left of Z. The others go to the system's conversion. */
static int table_key(int dik, int lang) {
    return (dik >= 2 && dik <= 13) || (dik >= 16 && dik <= 27) || (dik >= 30 && dik <= 41) || (dik >= 43 && dik <= 53) || dik == 83 ||
           (dik == 86 && lang != 1033);
}

int uikeys_char(unsigned code) {
    static const struct {
        unsigned char dik;
        char c;
    } k_pad[] = {{71, '7'}, {72, '8'}, {73, '9'}, {75, '4'}, {76, '5'}, {77, '6'}, {79, '1'}, {80, '2'}, {81, '3'}, {82, '0'}};
    int dik = (int)UIKEY_CODE(code), lang, c = 0;
    size_t i;
    if (dik == 57) return ' ';
    if (code & UIKEY_NUMLOCK) {
        for (i = 0; i < sizeof(k_pad) / sizeof(k_pad[0]); i++) {
            if (k_pad[i].dik == dik) return k_pad[i].c;
        }
    }
    lang = (int)settings_value("Keyboard Layout Override", 0.0f) & 0xFFFF;
    if (lang == 0) lang = plat_keyboard_language();
    if (lang == 0) return 0;
    if (lang != 1) {
        if (!game_table(lang)) lang = 1033;
        /* The game's tables are in the code page 850 of its fonts (sub_4AE090: the Italian "£" 0x9C, "ì" 0x8D;
           spec_langue 3.2); the standard layout's character (page 1252) is given in that page. */
        if (table_key(dik, lang)) c = cp850_from_cp1252((unsigned char)plat_key_char(code, lang));
    }
    /* Language 1, or a key the table leaves out: the system's conversion, with the keyboard as it is. */
    if (!c) c = plat_key_char(code, 0);
    return c;
}
