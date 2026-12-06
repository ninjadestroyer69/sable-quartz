/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "pc.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The PC's window and inputs (plat.h) through SDL3: the window made from rfpc.ini, its surface, events and focus, the
   keyboard, the mouse and the system's cursor, the pad the menus read. docs/PORTING_PC.md, "Window, display and Vulkan
   (step D2)" and "Commands". The game's own devices (JOY1 to JOY3, force feedback) are read through DirectInput itself,
   as the game reads them: plat_pc_dinput.c.

   plat_pad_read fills the Vita pad the main loop still reads (PlatPad), from the first game controller SDL knows as a
   gamepad (XInput or SDL's HIDAPI drivers: SDL's DirectInput is off, plat_pc.c): by position (south = cross, east =
   circle, west = square, north = triangle), the shoulders LB / RB = L1 / R1 (the page's tabs, main.c), the triggers
   LT / RT = the Vita's L / R (a list a page up or down), back = select, start = start, sticks, d-pad. The menus'
   cursor follows the pad while it is used (display.c hides the system's cursor and draws the port's cross); a text
   box opened from the pad gets the port's keyboard, which the pad drives (plat_text_start, pc_gamepad_last). The
   keyboard is no longer a pad: it is the game's (plat_keys), whose Enter and Escape the common code reads in the menus
   and Escape in the car as the game does (spec_pc_video 9.8.8).
   The mouse is no longer a finger on the Vita's touch screen (step B): it is the game's mouse (plat_mouse), which the
   common code brings into the interface's zone (display.c, spec_pc_video 4.6) and drives the menus with as the game
   (port choice ~Touch Gestures off, spec_pc_video 9.8). At the same time plat_pad_read takes the
   state the game's reads answer from until the next call: the keyboard by the DirectInput code of each key's position
   (plat_keys), the mouse (plat_mouse), the window's focus (plat_focus), the three slots (plat_joy_state). */

/* ---- the window's state ---- */

static SDL_Window *g_window;
static HWND g_hwnd;
static int g_quit, g_focus = 1;
/* plat_close_hold: the window's closing held, a close asked meanwhile */
static int g_close_hold, g_close_asked;
/* The surface (plat_surface_size): its size in pixels as the events left it (0 x 0 minimised), its change number. */
static int g_surface_w, g_surface_h;
static unsigned g_surface_n;

SDL_Window *pc_window(void) {
    return g_window;
}

int pc_window_windowed(void) {
    return g_window && !(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN);
}

/* The exclusive full screen of the options (ExclusiveFullscreen, UseConfigVideoMode with WindowedMode=0): its display
   mode set by pc_window_open, and asked of the driver by Vulkan (VK_EXT_full_screen_exclusive, vk_core.c). */
static int g_win_exclusive;

int pc_window_exclusive(void) {
    return g_win_exclusive;
}

int pc_quit_requested(void) {
    return g_quit;
}

void pc_surface_default(int *w, int *h) {
    int sw = pc_setting_int("Width", 1280), sh = pc_setting_int("Height", 720);
    if (w) *w = sw >= 320 ? sw : 320;
    if (h) *h = sh >= 240 ? sh : 240;
}

/* The surface's size now (0 x 0 while minimised); the number moves each time it changes. */
static void surface_check(void) {
    int w = 0, h = 0;
    if (!g_window) return;
    if (!(SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED)) SDL_GetWindowSizeInPixels(g_window, &w, &h);
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    if (w != g_surface_w || h != g_surface_h) {
        g_surface_w = w;
        g_surface_h = h;
        g_surface_n++;
    }
}

unsigned plat_surface_size(int *w, int *h) {
    if (!g_window) {
        /* Headless: the null renderer's screen, for ever. */
        pc_surface_default(w, h);
        return 0;
    }
    if (w) *w = g_surface_w;
    if (h) *h = g_surface_h;
    return g_surface_n;
}

/* ---- the system's cursor (spec_pc_video 4.6, 9.2, 9.3) ----
   The game sets its cursor with SetCursor and sets it again at each WM_SETCURSOR of its window; the window's class has
   none. Here SDL's window procedure is wrapped for that one message over the client area: the shape the game chose, or
   none while it is hidden. SDL_ShowCursor / SDL_HideCursor keep SDL's own state the same. */

static HCURSOR g_cursors[4];
static int g_cur_set, g_cur_visible, g_cur_shape;
static WNDPROC g_sdl_proc;
/* The pointer held (plat_mouse_capture): asked, and the system's taken by SDL's relative mode (none while it is). */
static int g_mouse_held, g_mouse_held_sys;
static float g_mouse_held_x, g_mouse_held_y;

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && g_cur_set) {
        SetCursor(g_cur_visible && !g_mouse_held_sys ? g_cursors[g_cur_shape] : 0);
        return TRUE;
    }
    return CallWindowProcW(g_sdl_proc, hwnd, msg, wp, lp);
}

void plat_cursor_load(int shape, const char *path) {
    HCURSOR c = 0;
    if (shape < 0 || shape > 3) return;
    if (path) {
        wchar_t *w = pc_wide(path);
        c = w ? LoadCursorFromFileW(w) : 0;
        free(w);
        pc_log("rfpc: cursor %d: %s %s", shape, path, c ? "loaded" : "not loaded (the system's instead)");
    }
    /* Without a file (and without the game's exe, plat_cursor_load_exe) the system's: 0 the arrow, 1 the waiting
       cursor (2 and 3 are never chosen). */
    if (!c) c = LoadCursorW(0, shape == 1 ? (LPCWSTR)IDC_WAIT : (LPCWSTR)IDC_ARROW);
    g_cursors[shape] = c;
}

int plat_cursor_load_exe(int shape, const char *exe_path, int resource) {
    /* The game's own shapes: the cursor resources 105 to 108 of the player's rFactor.exe, which the game takes with
       LoadCursor from its own module (sub_4A7A40). The file is mapped as data only (nothing of it runs) for the time of
       the call; the cursor is made at the system's cursor size, as LoadCursor makes it, and kept on its own. */
    HMODULE m;
    HCURSOR c = 0;
    wchar_t *w;
    if (shape < 0 || shape > 3 || !exe_path) return 0;
    w = pc_wide(exe_path);
    m = w ? LoadLibraryExW(w, 0, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE) : 0;
    free(w);
    if (m) {
        c = (HCURSOR)LoadImageW(m, MAKEINTRESOURCEW(resource), IMAGE_CURSOR, 0, 0, LR_DEFAULTSIZE);
        FreeLibrary(m);
    }
    pc_log("rfpc: cursor %d: %s, resource %d %s", shape, exe_path, resource, c ? "loaded" : "not loaded (the system's instead)");
    if (!c) return 0;
    g_cursors[shape] = c;
    return 1;
}

int plat_cursor_show(int visible, int shape) {
    POINT s, p;
    RECT r;
    if (!g_window) return 0;
    if (shape < 0 || shape > 3) shape = 0;
    g_cur_set = 1;
    g_cur_visible = visible != 0;
    g_cur_shape = shape;
    if (!g_cursors[shape]) plat_cursor_load(shape, 0);
    if (g_cur_visible) SDL_ShowCursor();
    else SDL_HideCursor();
    /* At once when the pointer is over the client area (the next WM_SETCURSOR would do it at its next move). */
    if (g_hwnd && GetCursorPos(&s) && WindowFromPoint(s) == g_hwnd) {
        p = s;
        if (ScreenToClient(g_hwnd, &p) && GetClientRect(g_hwnd, &r) && PtInRect(&r, p)) SetCursor(g_cur_visible ? g_cursors[shape] : 0);
    }
    return 1;
}

/* ---- the window ---- */

SDL_Window *pc_window_open(void) {
    SDL_PropertiesID props;
    SDL_DisplayID disp = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode *desk;
    SDL_Window *w;
    int sized = pc_setting_given("Width") || pc_setting_given("Height");
    int fullscreen = pc_setting_given("Fullscreen") ? pc_setting_int("Fullscreen", 0) != 0 : !sized;
    int exclusive = pc_setting_int("ExclusiveFullscreen", 0) != 0, width, height, n = 0, resizable = 1, refresh = pc_setting_int("Refresh", 0);
    float density;
    char how[200];
    PcVideoMode game;
    int use_game = 0;
    {
        /* Display=N: the N-th display SDL lists (1..), 0 the primary (the game's VideoDriver: one adapter, one screen). */
        int want = pc_setting_int("Display", 0);
        SDL_DisplayID *all = SDL_GetDisplays(&n);
        if (all && want >= 1 && want <= n) disp = all[want - 1];
        SDL_free(all);
    }
    if (pc_setting_int("UseConfigVideoMode", 0)) {
        /* Option UseConfigVideoMode (off by default): the game's own mode from Config.ini (plat_pc_vidmode.c). */
        char why[200];
        if (pc_config_video_mode(&game, why, sizeof(why))) {
            use_game = 1;
            if (game.screen_known) {
                SDL_DisplayID *all = SDL_GetDisplays(&n);
                int i;
                for (i = 0; all && i < n; i++) {
                    SDL_Rect r;
                    if (SDL_GetDisplayBounds(all[i], &r) && r.x == game.screen_x && r.y == game.screen_y) disp = all[i];
                }
                SDL_free(all);
            }
            pc_log("rfpc: UseConfigVideoMode: VideoMode %d of the game's %d modes of adapter %s (%s): %dx%d at %d Hz, %s", game.index, game.count,
                   game.adapter, game.guid, game.w, game.h, game.refresh, game.windowed ? "a window (WindowedMode=1)" : "full screen");
        } else {
            pc_log("rfpc: UseConfigVideoMode: %s; rfpc.ini's window instead", why);
        }
    }
    desk = SDL_GetDesktopDisplayMode(disp);
    width = pc_setting_int("Width", fullscreen && desk ? desk->w : 1280);
    height = pc_setting_int("Height", fullscreen && desk ? desk->h : 720);
    if (use_game) {
        /* The game's: the mode's size; full screen in that display mode (latency and Alt-Tab included), or a window of
           that client size that cannot be resized nor maximised (spec_pc_video 2.2). */
        width = game.w;
        height = game.h;
        fullscreen = !game.windowed;
        exclusive = fullscreen;
        refresh = game.refresh;
        resizable = 0;
    }
    if (width < 320) width = 320;
    if (height < 240) height = 240;
    props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "rFactor (Open-rFactor PC)");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(disp));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(disp));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, resizable != 0);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, fullscreen);
    w = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!w) {
        pc_log("rfpc: window: %s", SDL_GetError());
        return 0;
    }
    if (exclusive) {
        /* Option ExclusiveFullscreen (off by default): full screen in the display mode closest to Width x Height at
           Refresh Hz (0: the desktop's), as the game's exclusive full screen; SDL changes the display's mode while the
           window is in full screen (from the start with Fullscreen=1, or when it goes there). */
        SDL_DisplayMode mode;
        g_win_exclusive = 1;
        if (SDL_GetClosestFullscreenDisplayMode(disp, width, height, (float)refresh, true, &mode) && SDL_SetWindowFullscreenMode(w, &mode)) {
            snprintf(how, sizeof(how), "%s, exclusive (option %s): display mode %dx%d at %.2f Hz", fullscreen ? "full screen" : "window; full screen",
                     use_game ? "UseConfigVideoMode" : "ExclusiveFullscreen", mode.w, mode.h, (double)mode.refresh_rate);
        } else {
            snprintf(how, sizeof(how), "%s, borderless (ExclusiveFullscreen: no mode %dx%d, %s)", fullscreen ? "full screen" : "window; full screen", width,
                     height, SDL_GetError());
        }
    } else if (fullscreen) {
        /* Borderless on the desktop, at its definition and frequency (spec_pc_video 7.2). */
        SDL_SetWindowFullscreenMode(w, 0);
        snprintf(how, sizeof(how), "full screen, borderless at the desktop's %dx%d, %.2f Hz", desk ? desk->w : 0, desk ? desk->h : 0,
                 desk ? (double)desk->refresh_rate : 0.0);
    } else {
        snprintf(how, sizeof(how), "%s", use_game ? "window of the game's mode, fixed (option UseConfigVideoMode)" : "window");
    }
    SDL_SyncWindow(w);
    /* Width x Height are pixels of the surface (the game's modes are pixels): on a scaled desktop the window's points
       are fewer. */
    density = SDL_GetWindowPixelDensity(w);
    if (!fullscreen && density > 0.0f && (density < 0.999f || density > 1.001f)) {
        SDL_SetWindowSize(w, (int)((float)width / density + 0.5f), (int)((float)height / density + 0.5f));
        SDL_SyncWindow(w);
    }
    g_window = w;
    g_focus = (SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS) != 0;
    surface_check();
    g_hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(w), SDL_PROP_WINDOW_WIN32_HWND_POINTER, 0);
    if (g_hwnd) g_sdl_proc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)window_proc);
    /* The game's window: DirectInput's cooperative window and the game's keyboard (plat_pc_dinput.c). */
    pc_joy_window(g_hwnd);
    pc_log("rfpc: %s, surface %dx%d pixels (pixel density %.2f), display %d of %d%s", how, g_surface_w, g_surface_h, (double)density,
           (int)disp, n, g_focus ? "" : ", without the focus");
    return w;
}

int pc_text_active(void);                   /* plat_pc.c */
void pc_text_event(const char *utf8, int key); /* plat_pc.c: key 1 backspace, 2 enter, 3 escape */

/* ---- the keyboard: DirectInput key codes (DIK_*) by the key's position ----
   A DIK code is the key's set-1 scan code, 0x80 added for the keys sent with the E0 prefix: SDL's scancode of each,
   as SDL reads the scan codes of Windows (Pause and Num Lock by their DirectInput meaning: DIK_PAUSE 0xC5,
   DIK_NUMLOCK 0x45). The game names DIK 0 to 89 and 128 to 215; the other codes are held all the same. */

static const struct {
    unsigned char dik;
    unsigned short sc; /* SDL_Scancode */
} k_keys[] = {
    {0x01, SDL_SCANCODE_ESCAPE}, {0x02, SDL_SCANCODE_1}, {0x03, SDL_SCANCODE_2}, {0x04, SDL_SCANCODE_3},
    {0x05, SDL_SCANCODE_4}, {0x06, SDL_SCANCODE_5}, {0x07, SDL_SCANCODE_6}, {0x08, SDL_SCANCODE_7},
    {0x09, SDL_SCANCODE_8}, {0x0A, SDL_SCANCODE_9}, {0x0B, SDL_SCANCODE_0}, {0x0C, SDL_SCANCODE_MINUS},
    {0x0D, SDL_SCANCODE_EQUALS}, {0x0E, SDL_SCANCODE_BACKSPACE}, {0x0F, SDL_SCANCODE_TAB}, {0x10, SDL_SCANCODE_Q},
    {0x11, SDL_SCANCODE_W}, {0x12, SDL_SCANCODE_E}, {0x13, SDL_SCANCODE_R}, {0x14, SDL_SCANCODE_T},
    {0x15, SDL_SCANCODE_Y}, {0x16, SDL_SCANCODE_U}, {0x17, SDL_SCANCODE_I}, {0x18, SDL_SCANCODE_O},
    {0x19, SDL_SCANCODE_P}, {0x1A, SDL_SCANCODE_LEFTBRACKET}, {0x1B, SDL_SCANCODE_RIGHTBRACKET},
    {0x1C, SDL_SCANCODE_RETURN}, {0x1D, SDL_SCANCODE_LCTRL}, {0x1E, SDL_SCANCODE_A}, {0x1F, SDL_SCANCODE_S},
    {0x20, SDL_SCANCODE_D}, {0x21, SDL_SCANCODE_F}, {0x22, SDL_SCANCODE_G}, {0x23, SDL_SCANCODE_H},
    {0x24, SDL_SCANCODE_J}, {0x25, SDL_SCANCODE_K}, {0x26, SDL_SCANCODE_L}, {0x27, SDL_SCANCODE_SEMICOLON},
    {0x28, SDL_SCANCODE_APOSTROPHE}, {0x29, SDL_SCANCODE_GRAVE}, {0x2A, SDL_SCANCODE_LSHIFT},
    {0x2B, SDL_SCANCODE_BACKSLASH}, {0x2C, SDL_SCANCODE_Z}, {0x2D, SDL_SCANCODE_X}, {0x2E, SDL_SCANCODE_C},
    {0x2F, SDL_SCANCODE_V}, {0x30, SDL_SCANCODE_B}, {0x31, SDL_SCANCODE_N}, {0x32, SDL_SCANCODE_M},
    {0x33, SDL_SCANCODE_COMMA}, {0x34, SDL_SCANCODE_PERIOD}, {0x35, SDL_SCANCODE_SLASH}, {0x36, SDL_SCANCODE_RSHIFT},
    {0x37, SDL_SCANCODE_KP_MULTIPLY}, {0x38, SDL_SCANCODE_LALT}, {0x39, SDL_SCANCODE_SPACE},
    {0x3A, SDL_SCANCODE_CAPSLOCK}, {0x3B, SDL_SCANCODE_F1}, {0x3C, SDL_SCANCODE_F2}, {0x3D, SDL_SCANCODE_F3},
    {0x3E, SDL_SCANCODE_F4}, {0x3F, SDL_SCANCODE_F5}, {0x40, SDL_SCANCODE_F6}, {0x41, SDL_SCANCODE_F7},
    {0x42, SDL_SCANCODE_F8}, {0x43, SDL_SCANCODE_F9}, {0x44, SDL_SCANCODE_F10}, {0x45, SDL_SCANCODE_NUMLOCKCLEAR},
    {0x46, SDL_SCANCODE_SCROLLLOCK}, {0x47, SDL_SCANCODE_KP_7}, {0x48, SDL_SCANCODE_KP_8}, {0x49, SDL_SCANCODE_KP_9},
    {0x4A, SDL_SCANCODE_KP_MINUS}, {0x4B, SDL_SCANCODE_KP_4}, {0x4C, SDL_SCANCODE_KP_5}, {0x4D, SDL_SCANCODE_KP_6},
    {0x4E, SDL_SCANCODE_KP_PLUS}, {0x4F, SDL_SCANCODE_KP_1}, {0x50, SDL_SCANCODE_KP_2}, {0x51, SDL_SCANCODE_KP_3},
    {0x52, SDL_SCANCODE_KP_0}, {0x53, SDL_SCANCODE_KP_PERIOD}, {0x56, SDL_SCANCODE_NONUSBACKSLASH},
    {0x57, SDL_SCANCODE_F11}, {0x58, SDL_SCANCODE_F12}, {0x64, SDL_SCANCODE_F13}, {0x65, SDL_SCANCODE_F14},
    {0x66, SDL_SCANCODE_F15}, {0x67, SDL_SCANCODE_F16}, {0x68, SDL_SCANCODE_F17}, {0x69, SDL_SCANCODE_F18},
    {0x6A, SDL_SCANCODE_F19}, {0x6B, SDL_SCANCODE_F20}, {0x6C, SDL_SCANCODE_F21}, {0x6D, SDL_SCANCODE_F22},
    {0x6E, SDL_SCANCODE_F23}, {0x70, SDL_SCANCODE_INTERNATIONAL2}, {0x71, SDL_SCANCODE_LANG2},
    {0x72, SDL_SCANCODE_LANG1}, {0x73, SDL_SCANCODE_INTERNATIONAL1}, {0x76, SDL_SCANCODE_F24},
    {0x77, SDL_SCANCODE_LANG4}, {0x78, SDL_SCANCODE_LANG3}, {0x79, SDL_SCANCODE_INTERNATIONAL4},
    {0x7B, SDL_SCANCODE_INTERNATIONAL5}, {0x7D, SDL_SCANCODE_INTERNATIONAL3}, {0x7E, SDL_SCANCODE_KP_COMMA},
    {0x87, SDL_SCANCODE_AGAIN}, {0x88, SDL_SCANCODE_UNDO}, {0x8A, SDL_SCANCODE_PASTE}, {0x8D, SDL_SCANCODE_KP_EQUALS},
    {0x90, SDL_SCANCODE_MEDIA_PREVIOUS_TRACK}, {0x97, SDL_SCANCODE_CUT}, {0x98, SDL_SCANCODE_COPY},
    {0x99, SDL_SCANCODE_MEDIA_NEXT_TRACK}, {0x9C, SDL_SCANCODE_KP_ENTER}, {0x9D, SDL_SCANCODE_RCTRL},
    {0xA0, SDL_SCANCODE_MUTE}, {0xA2, SDL_SCANCODE_MEDIA_PLAY_PAUSE}, {0xA4, SDL_SCANCODE_MEDIA_STOP},
    {0xAC, SDL_SCANCODE_MEDIA_EJECT}, {0xAE, SDL_SCANCODE_VOLUMEDOWN}, {0xB0, SDL_SCANCODE_VOLUMEUP},
    {0xB2, SDL_SCANCODE_AC_HOME}, {0xB5, SDL_SCANCODE_KP_DIVIDE}, {0xB7, SDL_SCANCODE_PRINTSCREEN},
    {0xB8, SDL_SCANCODE_RALT}, {0xBB, SDL_SCANCODE_HELP}, {0xBE, SDL_SCANCODE_AC_NEW}, {0xBF, SDL_SCANCODE_AC_OPEN},
    {0xC0, SDL_SCANCODE_AC_CLOSE}, {0xC5, SDL_SCANCODE_PAUSE}, {0xC7, SDL_SCANCODE_HOME}, {0xC8, SDL_SCANCODE_UP},
    {0xC9, SDL_SCANCODE_PAGEUP}, {0xCB, SDL_SCANCODE_LEFT}, {0xCD, SDL_SCANCODE_RIGHT}, {0xCF, SDL_SCANCODE_END},
    {0xD0, SDL_SCANCODE_DOWN}, {0xD1, SDL_SCANCODE_PAGEDOWN}, {0xD2, SDL_SCANCODE_INSERT},
    {0xD3, SDL_SCANCODE_DELETE}, {0xD7, SDL_SCANCODE_AC_SAVE}, {0xD8, SDL_SCANCODE_AC_PRINT},
    {0xDB, SDL_SCANCODE_LGUI}, {0xDC, SDL_SCANCODE_RGUI}, {0xDD, SDL_SCANCODE_APPLICATION},
    {0xDE, SDL_SCANCODE_POWER}, {0xDF, SDL_SCANCODE_SLEEP}, {0xE3, SDL_SCANCODE_WAKE}, {0xE5, SDL_SCANCODE_AC_SEARCH},
    {0xE6, SDL_SCANCODE_AC_BOOKMARKS}, {0xE7, SDL_SCANCODE_AC_REFRESH}, {0xE8, SDL_SCANCODE_AC_STOP},
    {0xE9, SDL_SCANCODE_AC_FORWARD}, {0xEA, SDL_SCANCODE_AC_BACK}, {0xED, SDL_SCANCODE_MEDIA_SELECT},
};

static unsigned char g_keys[256]; /* DIK k held at the last plat_pad_read */
static unsigned char g_key_test[256]; /* frames DIK k is still held by the test command "key" (window.txt) */

static int key_down(SDL_Scancode sc) {
    int n = 0;
    const bool *state = SDL_GetKeyboardState(&n);
    return state && (int)sc < n && state[sc];
}

/* ---- the pad of the menus: the first gamepad SDL knows ---- */

static SDL_Gamepad *g_pad;
static SDL_JoystickID g_pad_id;
static int g_gamepad_last; /* the last input of the menus came from a gamepad */

int pc_gamepad_last(void) {
    return g_gamepad_last;
}

static void pad_open_first(void) {
    int n = 0, i;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (i = 0; ids && i < n && !g_pad; i++) {
        g_pad = SDL_OpenGamepad(ids[i]);
        g_pad_id = g_pad ? ids[i] : 0;
        if (g_pad) pc_log("rfpc: menu pad: \"%s\" (SDL gamepad)", SDL_GetGamepadName(g_pad));
    }
    SDL_free(ids);
}

/* ---- the mouse (plat_mouse; spec_pc_video 4.6, 9.4) ----
   Followed from SDL's events, as the game follows its window's messages: the pointer in the surface's pixels (SDL gives
   the window's points: times the pixel density), over the window or not, the buttons held, the wheel's messages
   counted (+1 forward, -1 backward, whatever their amount). plat_pad_read takes it for the frame; without the focus the
   buttons and the wheel give nothing and the pointer stays where it was. */

static PlatMouse g_mouse_live, g_mouse;
static int g_mouse_test; /* moved by the test commands (window.txt): read without the focus too */

static void mouse_at(float x, float y) {
    float d = g_window ? SDL_GetWindowPixelDensity(g_window) : 1.0f;
    if (d <= 0.0f) d = 1.0f;
    g_mouse_live.x = (int)(x * d);
    g_mouse_live.y = (int)(y * d);
}

static unsigned mouse_bit(Uint8 button) {
    return button == SDL_BUTTON_LEFT ? PLAT_MOUSE_LEFT : button == SDL_BUTTON_RIGHT ? PLAT_MOUSE_RIGHT : button == SDL_BUTTON_MIDDLE ? PLAT_MOUSE_MIDDLE : 0u;
}

void plat_mouse(PlatMouse *out) {
    *out = g_mouse;
}

void plat_mouse_capture(int on) {
    on = on != 0;
    if (on == g_mouse_held) return;
    g_mouse_held = on;
    if (!g_window) return;
    if (on) {
        /* Never the system's pointer for a test's mouse, nor without the focus. */
        if (g_mouse_test || !g_focus) return;
        SDL_GetMouseState(&g_mouse_held_x, &g_mouse_held_y);
        g_mouse_held_sys = SDL_SetWindowRelativeMouseMode(g_window, true);
        if (g_mouse_held_sys) SDL_HideCursor();
    } else if (g_mouse_held_sys) {
        SDL_SetWindowRelativeMouseMode(g_window, false);
        SDL_WarpMouseInWindow(g_window, g_mouse_held_x, g_mouse_held_y);
        if (g_cur_visible || !g_cur_set) SDL_ShowCursor();
        g_mouse_held_sys = 0;
    }
}

/* The mouse's position last taken as the player's own (plat_pad_read: a move of it takes the menus back from the pad). */
static int g_mouse_seen_x = -1, g_mouse_seen_y = -1;

/* The gamepad pointing in the menus (display_pad_cursor): the system's pointer, the game's cursor, put at the menus'
   cursor, only while the window has the focus; not a move of the player's mouse. */
int plat_mouse_warp(int x, int y) {
    float d;
    if (!g_window || !g_focus || g_mouse_test) {
        static int told;
        if (g_window && !told++) pc_log("rfpc: menus: the gamepad points, the system's pointer left alone (%s): the port's cross", g_mouse_test ? "a test's mouse" : "no focus");
        return 0;
    }
    d = SDL_GetWindowPixelDensity(g_window);
    if (d <= 0.0f) d = 1.0f;
    SDL_WarpMouseInWindow(g_window, (float)x / d, (float)y / d);
    {
        static int told;
        if (!told++) pc_log("rfpc: menus: the gamepad points, the system's pointer (the game's cursor) taken to %d,%d", x, y);
    }
    g_mouse_live.x = g_mouse.x = g_mouse_seen_x = x;
    g_mouse_live.y = g_mouse.y = g_mouse_seen_y = y;
    return 1;
}

/* ---- tests: window.txt ----
   A file window.txt in the run folder (RunDir) holds commands, run one a frame (at plat_pad_read), then it is deleted:
     size W H       the window, its surface W x H pixels (out of full screen)
     fullscreen     full screen (as Fullscreen=1: borderless, or exclusive with ExclusiveFullscreen=1)
     windowed       back to the window
     minimize       minimised (surface 0 x 0); restore: back
     move X Y       the mouse's pointer at (X, Y), pixels of the surface, over the window
     click X Y      moved there, the left button pressed for 3 frames, then released
     down, up       the left button (move while it is down: a drag)
     rdown, rup     the right button
     wheel N        N wheel messages (forward when positive)
     look DX DY     a move of the mouse by DX, DY pixels, the pointer left where it is (the drone camera's look)
     key K [N]      the key of DIK code K (decimal: 28 Enter, 1 Escape) held N frames (3 by default)
     capture NAME   the next frame's picture to captures/NAME.png (as capture.txt)
     log TEXT       a line in log.txt (a mark)
     wait N         N frames before the next command
     devicelost     the next presentation answers VK_ERROR_DEVICE_LOST: the device is let go of and made again as after
                    a reset by the graphics driver (none happens); surfacelost: the next acquisition answers
                    VK_ERROR_SURFACE_LOST_KHR (the surface and its swapchain made again)
     gpuaddr A      what held the GPU address A (0x...) by the driver's reports, as at a loss (diagnostic option
                    Checkpoints=1); gpuaddr 0: the ranges bound now, lowest first
     xpad ...       the simulated XInput pad, command NAME [V] a command as the game read it (plat_pc_xinput.c)
     joysim ...     game controllers of the tests in an order of their choice (plat_pc_dinput.c)
   Without a window (Headless) only xpad, joysim, command, presets, presetload, key, log and wait act.
   Looked for every 30 frames while no list runs. The mouse these commands move is read without the focus (a test
   started from a console may not get it). Nothing of this exists without the file. */

enum { CMDS_MAX = 512 };
static char g_cmds[CMDS_MAX][112];
static int g_ncmd, g_icmd, g_cmd_wait, g_up_in;
static char g_capture[96];
static int g_capture_ask;

int pc_capture_take(char *name, size_t cap) {
    if (!g_capture_ask) return 0;
    g_capture_ask = 0;
    snprintf(name, cap, "%s", g_capture);
    return 1;
}

static void window_points(int px, int py, int *w, int *h) {
    float d = SDL_GetWindowPixelDensity(g_window);
    if (d <= 0.0f) d = 1.0f;
    *w = (int)((float)px / d + 0.5f);
    *h = (int)((float)py / d + 0.5f);
}

static void test_command(const char *c) {
    int a = 0, b = 0;
    char word[16] = {0};
    sscanf(c, "%15s %d %d", word, &a, &b);
    if (!word[0]) return;
    pc_log("rfpc: test command: %s", c);
    if (pc_xpad_test_command(c)) return; /* "xpad ...", "command ..." (plat_pc_xinput.c) */
    if (pc_joy_test_command(c)) return;  /* "joysim ...": the game controllers of the tests (plat_pc_dinput.c) */
    if (!g_window) {
        /* Headless: the pad's and the commands' words only. */
        if (_stricmp(word, "wait") == 0) g_cmd_wait = a;
        else if (_stricmp(word, "key") == 0 && a > 0 && a < 256) g_key_test[a] = (unsigned char)(b > 0 && b < 256 ? b : 3);
        else if (_stricmp(word, "log") != 0) pc_log("rfpc: test command without a window: %s", c);
        return;
    }
    if (_stricmp(word, "size") == 0 && a > 0 && b > 0) {
        int w, h;
        if (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) SDL_SetWindowFullscreen(g_window, false);
        window_points(a, b, &w, &h);
        SDL_SetWindowSize(g_window, w, h);
        SDL_SyncWindow(g_window);
    } else if (_stricmp(word, "fullscreen") == 0) {
        SDL_SetWindowFullscreen(g_window, true);
        SDL_SyncWindow(g_window);
    } else if (_stricmp(word, "windowed") == 0) {
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SyncWindow(g_window);
    } else if (_stricmp(word, "minimize") == 0) {
        SDL_MinimizeWindow(g_window);
        SDL_SyncWindow(g_window);
    } else if (_stricmp(word, "raise") == 0) {
        /* The window brought to the front with the focus, when the system allows it. */
        SDL_RaiseWindow(g_window);
        SDL_SyncWindow(g_window);
        pc_log("rfpc: test command: raise: %s", (SDL_GetWindowFlags(g_window) & SDL_WINDOW_INPUT_FOCUS) ? "the focus" : "no focus");
    } else if (_stricmp(word, "restore") == 0) {
        SDL_RestoreWindow(g_window);
        SDL_SyncWindow(g_window);
    } else if (_stricmp(word, "move") == 0 || _stricmp(word, "click") == 0) {
        g_mouse_live.x = a;
        g_mouse_live.y = b;
        g_mouse_live.inside = 1;
        g_mouse_test = 1;
        if (_stricmp(word, "click") == 0) {
            g_mouse_live.buttons |= PLAT_MOUSE_LEFT;
            g_up_in = 3;
        }
    } else if (_stricmp(word, "down") == 0) {
        g_mouse_live.buttons |= PLAT_MOUSE_LEFT;
        g_mouse_test = 1;
    } else if (_stricmp(word, "up") == 0) {
        g_mouse_live.buttons &= ~(unsigned)PLAT_MOUSE_LEFT;
        g_mouse_test = 1;
    } else if (_stricmp(word, "rdown") == 0) {
        g_mouse_live.buttons |= PLAT_MOUSE_RIGHT;
        g_mouse_test = 1;
    } else if (_stricmp(word, "rup") == 0) {
        g_mouse_live.buttons &= ~(unsigned)PLAT_MOUSE_RIGHT;
        g_mouse_test = 1;
    } else if (_stricmp(word, "key") == 0 && a > 0 && a < 256) {
        g_key_test[a] = (unsigned char)(b > 0 && b < 256 ? b : 3);
    } else if (_stricmp(word, "wheel") == 0) {
        g_mouse_live.wheel += a;
        g_mouse_test = 1;
    } else if (_stricmp(word, "look") == 0) {
        g_mouse_live.dx += (float)a;
        g_mouse_live.dy += (float)b;
        g_mouse_test = 1;
    } else if (_stricmp(word, "capture") == 0) {
        const char *name = c + 7;
        while (*name == ' ') name++;
        snprintf(g_capture, sizeof(g_capture), "%s", name);
        g_capture_ask = 1;
    } else if (_stricmp(word, "wait") == 0) {
        g_cmd_wait = a;
    } else if (_stricmp(word, "devicelost") == 0) {
        /* the device lost as after a reset by the graphics driver, without one (vk_frame.c) */
        pc_gfx_test_lost(0);
    } else if (_stricmp(word, "surfacelost") == 0) {
        pc_gfx_test_lost(1);
    } else if (_stricmp(word, "gpuaddr") == 0) {
        /* what holds a GPU address, from the driver's report of its bindings (vk_core.c; with Checkpoints) */
        pc_gfx_test_addr(_strtoui64(c + 7, 0, 0));
    } else if (_stricmp(word, "recthreads") == 0) {
        /* the passes recorded by that many workers from the next frame (vk_frame.c; 0 none) */
        pc_gfx_test_record(a);
    } else if (_stricmp(word, "quit") == 0) {
        /* the program ends as when its window is closed (tests: a run of any length, the caches written) */
        g_quit = 1;
    } else if (_stricmp(word, "log") != 0) {
        pc_log("rfpc: test command not known: %s", c);
    }
}

static void test_commands(void) {
    static unsigned reads;
    reads++;
    if (g_up_in > 0 && --g_up_in == 0) g_mouse_live.buttons &= ~(unsigned)PLAT_MOUSE_LEFT;
    if (g_icmd >= g_ncmd) {
        char path[1024], line[160];
        wchar_t *wpath;
        FILE *f;
        if (reads % 30u != 0u) return;
        snprintf(path, sizeof(path), "%s/window.txt", plat_port_dir());
        wpath = pc_wide(path);
        f = wpath ? _wfopen(wpath, L"rb") : 0;
        if (!f) {
            free(wpath);
            return;
        }
        g_ncmd = g_icmd = 0;
        while (g_ncmd < CMDS_MAX && fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = 0;
            if (n && line[0] != ';' && line[0] != '#') snprintf(g_cmds[g_ncmd++], sizeof(g_cmds[0]), "%s", line);
        }
        fclose(f);
        DeleteFileW(wpath);
        free(wpath);
        pc_log("rfpc: test commands: %d lines from window.txt", g_ncmd);
    }
    if (g_cmd_wait > 0) {
        g_cmd_wait--;
        return;
    }
    if (g_icmd < g_ncmd) test_command(g_cmds[g_icmd++]);
}

/* ---- events ---- */

static void pump(void) {
    SDL_Event ev;
    SDL_WindowID id = g_window ? SDL_GetWindowID(g_window) : 0;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (g_close_hold) g_close_asked = 1;
            else g_quit = 1;
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_MINIMIZED:
        case SDL_EVENT_WINDOW_RESTORED:
            surface_check();
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            g_focus = 1;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            g_focus = 0;
            g_mouse_live.buttons = 0;
            break;
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
            g_mouse_live.inside = 1;
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            g_mouse_live.inside = 0;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (ev.motion.windowID == id) {
                float d = SDL_GetWindowPixelDensity(g_window);
                if (d <= 0.0f) d = 1.0f;
                /* the moves, held or not (plat_mouse_capture); the pointer stays where it is while held */
                g_mouse_live.dx += ev.motion.xrel * d;
                g_mouse_live.dy += ev.motion.yrel * d;
                if (!g_mouse_held) mouse_at(ev.motion.x, ev.motion.y);
                g_mouse_test = 0;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (ev.button.windowID == id) {
                if (!g_mouse_held) mouse_at(ev.button.x, ev.button.y);
                if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) g_mouse_live.buttons |= mouse_bit(ev.button.button);
                else g_mouse_live.buttons &= ~mouse_bit(ev.button.button);
                g_mouse_test = 0;
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (ev.wheel.windowID == id) {
                /* One message, one notch, whatever its amount (the game counts WM_MOUSEWHEEL messages). */
                float y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
                if (y > 0.0f) g_mouse_live.wheel++;
                else if (y < 0.0f) g_mouse_live.wheel--;
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!g_pad) pad_open_first();
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (g_pad && ev.gdevice.which == g_pad_id) {
                SDL_CloseGamepad(g_pad);
                g_pad = 0;
                g_pad_id = 0;
                pad_open_first(); /* the next gamepad still there stands for the Vita pad */
            }
            break;
        case SDL_EVENT_TEXT_INPUT:
            pc_text_event(ev.text.text, 0);
            break;
        case SDL_EVENT_KEY_DOWN:
            if (pc_text_active()) {
                if (ev.key.scancode == SDL_SCANCODE_BACKSPACE) pc_text_event(0, 1);
                else if (ev.key.scancode == SDL_SCANCODE_RETURN || ev.key.scancode == SDL_SCANCODE_KP_ENTER) pc_text_event(0, 2);
                else if (ev.key.scancode == SDL_SCANCODE_ESCAPE) pc_text_event(0, 3);
            }
            break;
        default:
            break;
        }
    }
    surface_check();
}

static unsigned char stick(Sint16 v) {
    return (unsigned char)(((int)v + 32768) >> 8);
}

void plat_pad_read(PlatPad *out) {
    static int text_frames, quit_after = -1;
    static unsigned frames;
    unsigned b = 0;
    int keys;
    size_t i;
    memset(out, 0, sizeof(*out));
    out->lx = out->ly = out->rx = out->ry = 128;
    pump();
    test_commands();
    if (g_quit) {
        pc_log("rfpc: the window was closed");
        plat_exit();
    }
    /* Tests: QuitAfter=N (rfpc.ini or --QuitAfter N) ends the program cleanly after N frames (one reading a frame). */
    if (quit_after < 0) quit_after = pc_setting_int("QuitAfter", 0);
    if (quit_after > 0 && ++frames >= (unsigned)quit_after) {
        pc_log("rfpc: QuitAfter %d frames reached", quit_after);
        plat_exit();
    }
    /* Headless without QuitAfter (nothing waits for the screen: a test word's lines pile up as fast as the machine
       goes): the run ends cleanly once its log.txt passes HeadlessLogLimit MiB (512 by default, 0 none), looked at
       every 1 024 frames. */
    if (!g_window && quit_after <= 0 && pc_setting_int("Headless", 0) && (frames++ & 1023u) == 0) {
        static int limit = -1;
        char path[1024];
        PlatStat st;
        if (limit < 0) limit = pc_setting_int("HeadlessLogLimit", 512);
        snprintf(path, sizeof(path), "%s/log.txt", plat_port_dir());
        if (limit > 0 && plat_stat(path, &st) == 0 && st.size > (uint64_t)limit << 20) {
            pc_log("rfpc: Headless without QuitAfter: log.txt passed HeadlessLogLimit %d MiB, the run ends", limit);
            plat_exit();
        }
    }
    /* While a text box takes the keyboard (and the frame after), its keys are neither the pad's nor the game's. The
       keyboard is read only while the window has the focus (the game reads no key without it). */
    if (pc_text_active()) text_frames = 2;
    else if (text_frames) text_frames--;
    keys = !text_frames && g_window && g_focus && (SDL_GetWindowFlags(g_window) & SDL_WINDOW_INPUT_FOCUS);
    memset(g_keys, 0, sizeof(g_keys));
    if (keys && !pc_kbd_read(g_keys)) {
        /* No DirectInput keyboard: SDL's state of each key, by its DIK code. */
        for (i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) g_keys[k_keys[i].dik] = (unsigned char)key_down((SDL_Scancode)k_keys[i].sc);
    }
    /* The keyboard is the game's alone (plat_keys): the common code reads its keys in the menus as the game does
       (Enter, Escape: spec_pc_video 9.8.8) and in the car (Escape). It no longer stands for the Vita's pad. The test
       command "key" holds one (read without the focus too). */
    for (i = 0; i < 256; i++) {
        if (g_key_test[i]) {
            g_keys[i] = 1;
            g_key_test[i]--;
        }
    }
    /* The mouse for this frame: the pointer, its buttons and the wheel's messages since the last frame; without the
       focus nothing but where the pointer last was. */
    if (!g_window) {
        memset(&g_mouse, 0, sizeof(g_mouse));
    } else if (g_focus || g_mouse_test) {
        g_mouse = g_mouse_live;
        g_mouse.present = 1;
    } else {
        g_mouse.present = 1;
        g_mouse.buttons = 0;
        g_mouse.wheel = 0;
        g_mouse.dx = g_mouse.dy = 0;
    }
    g_mouse_live.wheel = 0;
    g_mouse_live.dx = g_mouse_live.dy = 0;
    /* The pointer held is let go when no button is held any more or the focus is lost (plat_mouse_capture). */
    if (g_mouse_held && (!(g_mouse_live.buttons & (PLAT_MOUSE_LEFT | PLAT_MOUSE_RIGHT | PLAT_MOUSE_MIDDLE)) || (!g_focus && !g_mouse_test)))
        plat_mouse_capture(0);
    {
        /* The gamepad by position (or the test's simulated one, plat_pc_xinput.c): A B X Y as the Vita's cross,
           circle, square, triangle; LB / RB L1 / R1 (the page's tabs); LT / RT the Vita's L / R (a list a page up or
           down); Back select; Start. */
        static const unsigned bits[12] = {PLAT_BTN_CROSS, PLAT_BTN_CIRCLE, PLAT_BTN_SQUARE, PLAT_BTN_TRIANGLE,
                                          PLAT_BTN_L1,    PLAT_BTN_R1,     PLAT_BTN_SELECT, PLAT_BTN_START,
                                          PLAT_BTN_L3,    PLAT_BTN_R3,     0,               0};
        static const SDL_GamepadButton order[12] = {
            SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,          SDL_GAMEPAD_BUTTON_WEST,           SDL_GAMEPAD_BUTTON_NORTH,
            SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START,
            SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_GUIDE,   SDL_GAMEPAD_BUTTON_MISC1};
        static unsigned last_buttons, last_dpad;
        unsigned pb = 0, dpad = 0, gb = 0;
        short ax[6] = {0, 0, 0, 0, 0, 0};
        int have = pc_xpad_sim_menu(&pb, &dpad, ax);
        if (!have && g_pad) {
            have = 1;
            for (i = 0; i < 12; i++) {
                if (SDL_GetGamepadButton(g_pad, order[i])) pb |= 1u << i;
            }
            dpad = (SDL_GetGamepadButton(g_pad, SDL_GAMEPAD_BUTTON_DPAD_UP) ? 1u : 0u) | (SDL_GetGamepadButton(g_pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) ? 2u : 0u) |
                   (SDL_GetGamepadButton(g_pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) ? 4u : 0u) | (SDL_GetGamepadButton(g_pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) ? 8u : 0u);
            ax[0] = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX);
            ax[1] = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTY);
            ax[2] = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTX);
            ax[3] = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTY);
            ax[4] = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
            ax[5] = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        }
        if (have) {
            for (i = 0; i < 12; i++) {
                if (pb & (1u << i)) gb |= bits[i];
            }
            if (dpad & 1u) gb |= PLAT_BTN_UP;
            if (dpad & 2u) gb |= PLAT_BTN_RIGHT;
            if (dpad & 4u) gb |= PLAT_BTN_DOWN;
            if (dpad & 8u) gb |= PLAT_BTN_LEFT;
            if (ax[4] > 16384) gb |= PLAT_BTN_LTRIGGER;
            if (ax[5] > 16384) gb |= PLAT_BTN_RTRIGGER;
            out->lx = stick(ax[0]);
            out->ly = stick(ax[1]);
            out->rx = stick(ax[2]);
            out->ry = stick(ax[3]);
            /* The last input of the menus: the gamepad's when one of its buttons is pressed or a stick pushed. */
            if ((pb & ~last_buttons) || (dpad & ~last_dpad) || ax[0] < -13000 || ax[0] > 13000 || ax[1] < -13000 || ax[1] > 13000 ||
                ax[2] < -13000 || ax[2] > 13000 || ax[3] < -13000 || ax[3] > 13000)
                g_gamepad_last = 1;
            last_buttons = pb;
            last_dpad = dpad;
        }
        b |= gb;
    }
    {
        /* The keyboard's keys and the mouse take the menus back from the gamepad (not the pointer the pad moved itself,
           plat_mouse_warp: a pixel of slack for its way through the window's points). */
        static unsigned char keys_before[256];
        int *mx = &g_mouse_seen_x, *my = &g_mouse_seen_y;
        for (i = 1; i < 256; i++) {
            if (g_keys[i] && !keys_before[i]) g_gamepad_last = 0;
        }
        memcpy(keys_before, g_keys, sizeof(keys_before));
        if (g_mouse.present && (abs(g_mouse.x - *mx) > 1 || abs(g_mouse.y - *my) > 1 || g_mouse.buttons || g_mouse.wheel)) {
            if (*mx >= 0) g_gamepad_last = 0;
            *mx = g_mouse.x;
            *my = g_mouse.y;
        }
    }
    out->buttons = b;
    /* The game's three slots, read now (plat_pc_dinput.c). */
    pc_joy_read();
}

/* ---- the game's keyboard and focus ---- */

void plat_keys(unsigned char down[256]) {
    memcpy(down, g_keys, sizeof(g_keys));
}

/* ---- the game's keyboard typing in the menus' boxes (plat.h; spec_pc_entrees 4.1, spec_pc_video 9.8.8) ----
   The common code makes the game's queue of keys from plat_keys and asks here for a key's character. The language is
   the active Windows layout's; none while the menus follow the gamepad (its boxes then take the port's keyboard). A
   key's character comes from ToAsciiEx on the layout of the language asked for: the active one, or another layout of
   that language the user has installed (GetKeyboardLayoutList: the program never loads a layout into the system);
   without one, the active layout (port, M: the game has its own tables of characters for its languages). Language 0:
   the active layout with the keyboard as Windows holds it (the game's "Windows conversion"); otherwise the key state is
   made from the code's modifiers (UIKEY_SHIFT 0x8000, UIKEY_ALT 0x2000 as AltGr, UIKEY_NUMLOCK 0x4000 as Num Lock on; a
   Ctrl held, UIKEY_CTRL, changes nothing, as in the game's tables). A dead key gives its own sign (pressed twice to
   leave no accent waiting in the layout). */

void plat_close_hold(int on) {
    g_close_hold = on != 0;
}

int plat_close_asked(void) {
    int was = g_close_asked;
    g_close_asked = 0;
    return was;
}

void plat_window_title(const char *utf8) {
    if (g_window && utf8) SDL_SetWindowTitle(g_window, utf8);
}

int plat_keyboard_language(void) {
    UINT_PTR hkl;
    if (!g_window || g_gamepad_last) return 0;
    hkl = (UINT_PTR)GetKeyboardLayout(0);
    return LOWORD(hkl) ? (int)LOWORD(hkl) : 1033;
}

static HKL layout_of(int language) {
    HKL active = GetKeyboardLayout(0), list[32];
    int n, i;
    if ((int)LOWORD((UINT_PTR)active) == language) return active;
    n = GetKeyboardLayoutList(32, list);
    for (i = 0; i < n; i++) {
        if ((int)LOWORD((UINT_PTR)list[i]) == language) return list[i];
    }
    return active;
}

int plat_key_char(unsigned code, int language) {
    unsigned dik = code & 0xFFFu;
    BYTE state[256];
    WORD out[2] = {0, 0};
    HKL hkl;
    UINT vk, scan;
    int n;
    if (dik == 0 || dik > 0xFF) return 0;
    hkl = language ? layout_of(language) : GetKeyboardLayout(0);
    memset(state, 0, sizeof(state));
    if (!language) {
        if (!GetKeyboardState(state)) return 0;
    } else {
        /* The game's tables read Shift and Alt only: a Ctrl held types the key's character all the same. */
        if (code & 0x8000u) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
        if (code & 0x2000u) state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_MENU] = state[VK_RMENU] = 0x80;
        if (code & 0x4000u) state[VK_NUMLOCK] = 0x01;
    }
    scan = dik < 0x80u ? dik : (0xE000u | (dik & 0x7Fu));
    vk = MapVirtualKeyExW(scan, MAPVK_VSC_TO_VK_EX, hkl);
    if (!vk) return 0;
    n = ToAsciiEx(vk, dik & 0x7Fu, state, out, 0, hkl);
    if (n < 0) n = ToAsciiEx(vk, dik & 0x7Fu, state, out, 0, hkl);
    if (n < 1 || (out[0] & 0xFFu) < 32u || (out[0] & 0xFFu) == 127u) return 0;
    return (int)(out[0] & 0xFFu);
}

/* The window's focus (SDL_EVENT_WINDOW_FOCUS_GAINED / LOST); without a window (Headless) the program is always the
   active one. The common code pauses a session when it is lost and resumes it when it comes back, and sleeps Inactive
   Sleep Time meanwhile (display.c, spec_pc_video 2.3, 9.6). */
int plat_focus(void) {
    return !g_window ? 1 : g_focus;
}

/* Option NoFocusPause (off by default: it changes the game's behaviour): a session is not paused when the focus is lost;
   the rest of the game's rule stays (Inactive Sleep Time in the background, the keyboard and the mouse unread, the
   force feedback reset when the focus comes back). */
int plat_focus_pause(void) {
    static int no_pause = -1;
    if (no_pause < 0) no_pause = pc_setting_int("NoFocusPause", 0) != 0;
    return !no_pause;
}
