/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* Text boxes of the menus (TEXTINPUT_* gizmos: setup, replay, controller and profile names...). The game types into
   them with the PC keyboard (spec_pc_video 9.8.8): a press on a box (or the SimulateClick of the button that opened its
   page) gives it the keyboard, the game's queue of keys (uikeys.h) types into it, Backspace deletes, Tab gives the
   keyboard to the page's next box, Enter ends the typing, Escape empties the box and ends it, a left press anywhere
   takes the keyboard back first (the text stays as typed); nothing presses the page's EnterTarget then. A machine
   without a keyboard to type with (the Vita; a PC driven by its gamepad, plat_keyboard_language) opens the system
   keyboard (IME dialog) instead; without it (the dialog cannot start, or the word "noime" in vita3k.txt) the port draws
   its own keyboard: d-pad and Cross or touch on a key, Square deletes, Start is Enter, Circle cancels.

   Each box keeps its text under its gizmo kind; the page handlers read it (textinput_text) and may propose one
   (textinput_set) when their page is shown. */

#define TEXTINPUT_LEN 256

const char *textinput_text(const char *kind);
void textinput_set(const char *kind, const char *text);
/* Opens the keyboard on that box, starting from its text. 0 when another box is being typed. Only printable ASCII is
   kept (the UI fonts, the file system); the boxes that name a file or a profile folder (all but the birth date, the
   location and the chat lines) also drop \ / : * ? " < > | and the outer spaces. */
int textinput_open(const char *kind);
/* The font the box is drawn in (its AttributeSet's), for the game's width limit (spec_interface_restante 3.1). */
void textinput_box_font(const char *font);
/* 1: the port's keyboard even when the system dialog would open (autotest word "noime"). */
void textinput_port_keyboard(int on);
/* 1 from textinput_open until the keyboard closes. */
int textinput_active(void);
/* 1 while the system dialog or the port's keyboard is open: the main loop leaves the pad to it (textinput_frame) and
   keeps drawing the menu under it. 0 while the game's keyboard types (the menus go on). */
int textinput_modal(void);
/* 1 while a box has the game's keyboard (textinput_keys). */
int textinput_keys_mode(void);
/* That box's frame: this frame's queue of keys (uikeys.h). TEXTINPUT_TAB when Tab asks for the page's next box (the
   main loop finds it and opens it), else 0. */
enum { TEXTINPUT_TAB = 1 };
struct UiKeys;
int textinput_keys(const struct UiKeys *keys);
/* The box gives the keyboard back, its text kept as typed (a left press elsewhere, the game's sub_510FE0). */
void textinput_blur(void);
/* Whatever keyboard is open closes, as the player's cancel: the port's keyboard and the system's (its text not taken;
   the system's closes over the next frames, textinput_frame), the game's keyboard gives the box back (textinput_blur).
   The menu themes' ui.typing(false) and the themes' tests (themetest, themeflow); nothing else calls it. */
void textinput_cancel(void);
/* The kind being typed ("" when none). */
const char *textinput_kind(void);
/* Main loop, every frame while active: the system dialog's state, or the port keyboard's input (pressed: buttons
   pressed this frame, tap: a new touch at (x, y) in menu space). */
void textinput_frame(unsigned pressed, int tap, int x, int y);
/* The port keyboard over the menu (nothing with the system dialog, which the system draws). */
void textinput_draw(void);
/* After the keyboard closed: TEXTINPUT_DONE_ENTER (the text was taken with Enter: the page's EnterTarget is pressed),
   TEXTINPUT_DONE_CANCEL, or 0. Reading clears it. */
enum { TEXTINPUT_DONE_ENTER = 1, TEXTINPUT_DONE_CANCEL };
int textinput_take_done(void);
/* A box's own action at Enter (hook(kind, text) returns 1 when it took the text: the box is emptied and, with the game's
   keyboard, keeps it): the session's chat (sub_4C3BB0). textinput_press_enter: that Enter on a box's text (test words). */
void textinput_set_enter_hook(int (*hook)(const char *kind, const char *text));
int textinput_press_enter(const char *kind);
