/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The game's keyboard queue of the interface (spec_pc_entrees 4.1, spec_pc_video 9.8.8; PORTING "Menu mouse (PC) and
   touch screen (Vita)", point 8): each frame, every key "pressed" this frame goes into a queue with the modifiers
   held, and the queue goes to the text box that has the keyboard, else to the page (Enter, Escape, Ctrl+F). A key is
   pressed at the frame it goes down; held, it is pressed again according to its mode: 0 never, 1 after 0.5 s then every
   0.1 s, 2 every frame. Typing in a box, every key takes mode 1 but Escape and Enter (0) and the Ctrl, Alt and Shift
   keys (2); otherwise the menus' fixed modes (the controls' table). The characters come from the key and the
   modifiers through the keyboard's language (the controller file's Keyboard Layout Override). The keys come from
   plat_keys (DIK position codes): the Vita has none, its queue stays empty. */

enum {
    UIKEY_CTRL = 0x1000,    /* left or right Ctrl held */
    UIKEY_ALT = 0x2000,     /* left or right Alt held */
    UIKEY_NUMLOCK = 0x4000, /* the Num Lock key held (not its light) */
    UIKEY_SHIFT = 0x8000    /* left or right Shift held; a Caps Lock key held turns it over for the letters */
};
#define UIKEY_CODE(code) ((code) & 0xFFFu) /* the DIK code of a queued key */
#define UIKEYS_MAX 64

typedef struct UiKeys {
    int n;
    unsigned short code[UIKEYS_MAX]; /* DIK | UIKEY_* */
} UiKeys;

/* This frame's queue from the keys held now (plat_keys) and the frame's real time dt in seconds; typing: a text box has
   the keyboard (its modes). */
void uikeys_frame(UiKeys *out, float dt, int typing);
/* 1 when that exact code (modifiers included) is in the queue. */
int uikeys_has(const UiKeys *k, unsigned code);
/* The character a queued key types (the game's conversion): Space always ' ', a keypad digit with Num Lock held its
   digit, else the keyboard's language (Keyboard Layout Override, else the system's keyboard; a language the game has
   no table for types as US English, 1 the system's own conversion); 0 when the key types nothing (Latin-1 byte). */
int uikeys_char(unsigned code);
