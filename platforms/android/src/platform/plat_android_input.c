/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "plat_android.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>
#include <string.h>
#include <stdlib.h>
#ifdef __ANDROID__
#include <jni.h>
#include <SDL3/SDL_system.h>
/* SDL 3.2.0+ names (the CI builds with SDL 3.2.8). */
#define RF_SDL_ANDROID_JNIENV SDL_GetAndroidJNIEnv
#define RF_SDL_ANDROID_ACTIVITY SDL_GetAndroidActivity
#endif

static SDL_Window *g_win;
static int g_w=1280,g_h=720;
static int g_focus = 1;
static unsigned g_surface_seq = 1;
static uint8_t g_keys[512];
static float g_mouse_dx, g_mouse_dy;
static int g_mouse_x, g_mouse_y, g_mouse_inside = 1;
static unsigned g_mouse_buttons;
static int g_mouse_wheel;
static float g_touch_steer;
static int g_touch_steer_set;
static float g_touch_look_x, g_touch_look_y;
static int g_touch_look_set;
static float g_axis[6];
static int g_axis_set[6];
static int g_text_active;
static int g_text_done;
static int g_text_overlay;      /* TASK036: a real EditText holds the keyboard (Gboard) */
static char g_text_buf[512];
static int g_text_max = 255;

/* TASK036: the SDL Android soft keyboard did not appear on the tablet (the menu
   stayed modal with no keyboard), so text input goes through a real EditText
   overlay: Gboard always attaches to an EditText. The port's ABCD keyboard is
   the fallback when the overlay cannot be created. */
#ifdef __ANDROID__
static JNIEnv *overlay_env(jobject *activity) {
    JNIEnv *env = (JNIEnv *)RF_SDL_ANDROID_JNIENV();
    *activity = (jobject)RF_SDL_ANDROID_ACTIVITY();
    return (env && *activity) ? env : NULL;
}
static int overlay_show(const char *initial, int max_len) {
    JNIEnv *env; jobject activity; jclass cls; jmethodID m; jstring js; int ok = 0;
    if (!(env = overlay_env(&activity))) return 0;
    cls = (*env)->GetObjectClass(env, activity);
    if (!cls) return 0;
    m = (*env)->GetMethodID(env, cls, "showTextInputOverlay", "(Ljava/lang/String;I)V");
    if (m) {
        js = (*env)->NewStringUTF(env, initial ? initial : "");
        if (js) {
            (*env)->CallVoidMethod(env, activity, m, js, (jint)max_len);
            (*env)->DeleteLocalRef(env, js);
            ok = !(*env)->ExceptionCheck(env);
            if (!ok) (*env)->ExceptionClear(env);
        }
    }
    (*env)->DeleteLocalRef(env, cls);
    return ok;
}
static int overlay_state(void) {
    JNIEnv *env; jobject activity; jclass cls; jmethodID m; jint st = 0;
    if (!(env = overlay_env(&activity))) return 0;
    cls = (*env)->GetObjectClass(env, activity);
    if (!cls) return 0;
    m = (*env)->GetMethodID(env, cls, "textInputOverlayState", "()I");
    if (m) { st = (*env)->CallIntMethod(env, activity, m); if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); st = 0; } }
    (*env)->DeleteLocalRef(env, cls);
    return (int)st;
}
static void overlay_text(char *out, size_t cap) {
    JNIEnv *env; jobject activity; jclass cls; jmethodID m;
    out[0] = 0;
    if (!(env = overlay_env(&activity))) return;
    cls = (*env)->GetObjectClass(env, activity);
    if (!cls) return;
    m = (*env)->GetMethodID(env, cls, "textInputOverlayText", "()Ljava/lang/String;");
    if (m) {
        jstring js = (jstring)(*env)->CallObjectMethod(env, activity, m);
        if (js) {
            const char *u = (*env)->GetStringUTFChars(env, js, NULL);
            if (u) { snprintf(out, cap, "%s", u); (*env)->ReleaseStringUTFChars(env, js, u); }
            (*env)->DeleteLocalRef(env, js);
        }
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
}
static void overlay_cancel(void) {
    JNIEnv *env; jobject activity; jclass cls; jmethodID m;
    if (!(env = overlay_env(&activity))) return;
    cls = (*env)->GetObjectClass(env, activity);
    if (!cls) return;
    m = (*env)->GetMethodID(env, cls, "cancelTextInputOverlay", "()V");
    if (m) { (*env)->CallVoidMethod(env, activity, m); if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env); }
    (*env)->DeleteLocalRef(env, cls);
}
#else
static int overlay_show(const char *initial, int max_len) { (void)initial; (void)max_len; return 0; }
static int overlay_state(void) { return 0; }
static void overlay_text(char *out, size_t cap) { if (out && cap) out[0] = 0; }
static void overlay_cancel(void) {}
#endif

SDL_Window *android_window(void) { return g_win; }

#ifdef __ANDROID__
/* TASK035: the on-screen controls call these (MFactorActivity native methods). */
JNIEXPORT void JNICALL Java_com_mfactor_openrfactor_MFactorActivity_nativeKey(JNIEnv *env, jclass cls, jint sc, jboolean down) {
    (void)env; (void)cls;
    if (sc >= 0 && sc < (jint)sizeof(g_keys)) g_keys[sc] = down ? 1 : 0;
    /* a real SDL event too: the race's pause menu is event-driven, the polled state alone was not enough */
    if (sc >= 0) {
        SDL_Event e;
        memset(&e, 0, sizeof(e));
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = (SDL_Scancode)sc;
        e.key.key = SDL_GetKeyFromScancode((SDL_Scancode)sc, SDL_KMOD_NONE, false);
        e.key.down = down ? true : false;
        SDL_PushEvent(&e);
    }
}
JNIEXPORT void JNICALL Java_com_mfactor_openrfactor_MFactorActivity_nativeSteer(JNIEnv *env, jclass cls, jfloat v) {
    (void)env; (void)cls;
    g_touch_steer = v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
    g_touch_steer_set = 1;
}
JNIEXPORT void JNICALL Java_com_mfactor_openrfactor_MFactorActivity_nativeLook(JNIEnv *env, jclass cls, jfloat x, jfloat y) {
    (void)env; (void)cls;
    g_touch_look_x = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
    g_touch_look_y = y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y;
    g_touch_look_set = 1;
}
JNIEXPORT void JNICALL Java_com_mfactor_openrfactor_MFactorActivity_nativeAxis(JNIEnv *env, jclass cls, jint axis, jfloat value) {
    (void)env; (void)cls;
    if (axis >= 0 && axis < 6) {
        if (value < -1.0f) value = -1.0f;
        if (value > 1.0f) value = 1.0f;
        g_axis[axis] = value;
        g_axis_set[axis] = 1;
    }
}
#endif
void android_input_init(void) { g_w=1280; g_h=720; g_focus=1; g_surface_seq=1; }

static void ensure_window(void) {
    if (g_win) return;
    /* gfx backend may create the real window; reuse it if present */
    g_win = SDL_GL_GetCurrentWindow();
    if (g_win) return;
    /* fallback: do not create a competing "Termux" window on Android */
}

unsigned plat_surface_size(int *w, int *h) {
    ensure_window();
    if (!g_win) g_win = SDL_GL_GetCurrentWindow();
    if (g_win) SDL_GetWindowSizeInPixels(g_win, &g_w, &g_h);
    if (w) *w = g_w; if (h) *h = g_h;
    return g_surface_seq;
}

void android_input_pump(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT: android_request_close(); break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED: g_focus = 1; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: g_focus = 0; break;
        case SDL_EVENT_WINDOW_RESIZED: g_w = e.window.data1; g_h = e.window.data2; g_surface_seq++; break;
        case SDL_EVENT_MOUSE_MOTION:
            g_mouse_x = (int)e.motion.x; g_mouse_y = (int)e.motion.y;
            g_mouse_dx += e.motion.xrel; g_mouse_dy += e.motion.yrel; g_mouse_inside = 1; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            unsigned bit = 0;
            if (e.button.button == SDL_BUTTON_LEFT) bit = PLAT_MOUSE_LEFT;
            else if (e.button.button == SDL_BUTTON_RIGHT) bit = PLAT_MOUSE_RIGHT;
            else if (e.button.button == SDL_BUTTON_MIDDLE) bit = PLAT_MOUSE_MIDDLE;
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) g_mouse_buttons |= bit; else g_mouse_buttons &= ~bit;
            g_mouse_x = (int)e.button.x; g_mouse_y = (int)e.button.y; g_mouse_inside = 1;
        } break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (e.wheel.y > 0) g_mouse_wheel += (int)e.wheel.y;
            else if (e.wheel.y < 0) g_mouse_wheel += (int)e.wheel.y;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            SDL_Scancode sc = e.key.scancode;
            if ((unsigned)sc < sizeof(g_keys)) g_keys[sc] = (e.type == SDL_EVENT_KEY_DOWN) ? 1 : 0;
            if (e.type == SDL_EVENT_KEY_DOWN && g_text_active) {
                if (e.key.key == SDLK_BACKSPACE) { size_t n=strlen(g_text_buf); if(n>0) g_text_buf[n-1]=0; }
                else if (e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) { g_text_done = PLAT_TEXT_ENTER; g_text_active = 0; }
                else if (e.key.key == SDLK_ESCAPE) { g_text_done = PLAT_TEXT_CANCEL; g_text_active = 0; }
            }
        } break;
        case SDL_EVENT_TEXT_INPUT:
            if (g_text_active) {
                size_t n=strlen(g_text_buf), m=strlen(e.text.text);
                if (n+m < (size_t)g_text_max && n+m+1 < sizeof(g_text_buf)) { memcpy(g_text_buf+n,e.text.text,m+1); }
            } break;
        case SDL_EVENT_TEXT_EDITING:
            /* IME composition (Gboard): the composing text replaces what it composes. Kept simple:
               append the composition so the user sees it; the final TEXT_INPUT commits it. */
            break;
        default: break;
        }
    }
}

void plat_pad_read(PlatPad *out) {
    ensure_window();
    android_input_pump();
    memset(out, 0, sizeof(*out));
    out->lx = 128; out->ly = 128; out->rx = 128; out->ry = 128;
    if (g_keys[SDL_SCANCODE_UP]) out->buttons |= PLAT_BTN_UP;
    if (g_keys[SDL_SCANCODE_DOWN]) out->buttons |= PLAT_BTN_DOWN;
    if (g_keys[SDL_SCANCODE_LEFT]) out->buttons |= PLAT_BTN_LEFT;
    if (g_keys[SDL_SCANCODE_RIGHT]) out->buttons |= PLAT_BTN_RIGHT;
    if (g_keys[SDL_SCANCODE_RETURN]) out->buttons |= PLAT_BTN_CROSS;
    if (g_keys[SDL_SCANCODE_ESCAPE]) out->buttons |= PLAT_BTN_CIRCLE;
    if (g_keys[SDL_SCANCODE_BACKSPACE]) out->buttons |= PLAT_BTN_TRIANGLE;
    if (g_keys[SDL_SCANCODE_SPACE]) out->buttons |= PLAT_BTN_SQUARE;
    if (g_keys[SDL_SCANCODE_F1]) out->buttons |= PLAT_BTN_START;
    if (g_keys[SDL_SCANCODE_F2]) out->buttons |= PLAT_BTN_SELECT;
    if (g_keys[SDL_SCANCODE_Q]) out->buttons |= PLAT_BTN_L1;
    if (g_keys[SDL_SCANCODE_E]) out->buttons |= PLAT_BTN_R1;
    if (g_keys[SDL_SCANCODE_LCTRL]) out->buttons |= PLAT_BTN_LTRIGGER;
    if (g_keys[SDL_SCANCODE_LSHIFT]) out->buttons |= PLAT_BTN_RTRIGGER;
    if (g_keys[SDL_SCANCODE_A]) out->lx = 0;
    if (g_keys[SDL_SCANCODE_D]) out->lx = 255;
    /* Arrow keyboard controls: Left/Right steer; LEFT/RIGHT d-pad is also emitted. */
    if (g_keys[SDL_SCANCODE_LEFT]) out->lx = 0;
    if (g_keys[SDL_SCANCODE_RIGHT]) out->lx = 255;
    /* Up / Down also drive the LY axis: controller files commonly bind
       Accelerate / Brake to it (e.g. "(1,4)" / "(1,3)" = +ly / -ly) */
    if (g_keys[SDL_SCANCODE_UP]) out->ly = 0;
    if (g_keys[SDL_SCANCODE_DOWN]) out->ly = 255;
    /* Analog throttle/brake from touch pedals (axis 1=throttle, axis 2=brake, 0..1) */
    if (g_axis_set[1] || g_axis_set[2]) {
        float throttle = g_axis_set[1] ? g_axis[1] : 0.0f;
        float brake = g_axis_set[2] ? g_axis[2] : 0.0f;
        if (throttle < 0.0f) throttle = 0.0f; if (throttle > 1.0f) throttle = 1.0f;
        if (brake < 0.0f) brake = 0.0f; if (brake > 1.0f) brake = 1.0f;
        if (throttle > 0.001f || brake > 0.001f) {
            float v = throttle - brake; /* -1..1 */
            out->ly = (unsigned char)(128 - (int)(v * 127.0f));
        } else if (!g_keys[SDL_SCANCODE_UP] && !g_keys[SDL_SCANCODE_DOWN] && !g_keys[SDL_SCANCODE_W] && !g_keys[SDL_SCANCODE_S]) {
            out->ly = 128;
        }
    }
    /* TASK035: the look pad drives the right stick (look left/right, rear look, free look) */
    if (g_touch_look_set && (g_touch_look_x != 0.0f || g_touch_look_y != 0.0f)) {
        out->rx = (unsigned char)(128 + (int)(g_touch_look_x * 127.0f));
        out->ry = (unsigned char)(128 + (int)(g_touch_look_y * 127.0f));
    }
    /* TASK035: the on-screen steering pad (analog axis, and the d-pad buttons
       for controller files that bind steering to buttons) */
    if (g_touch_steer_set) {
        out->lx = (unsigned char)(128 + (int)(g_touch_steer * 127.0f));
        /* Controller files bind steering to different pad buttons: the d-pad
           and the stick clicks (R3/L3) are all offered at once. */
        if (g_touch_steer < -0.3f) { out->buttons |= PLAT_BTN_LEFT; out->buttons |= PLAT_BTN_R3; }
        if (g_touch_steer > 0.3f) { out->buttons |= PLAT_BTN_RIGHT; out->buttons |= PLAT_BTN_L3; }
    }
    if (g_keys[SDL_SCANCODE_W]) out->ly = 0;
    if (g_keys[SDL_SCANCODE_S]) out->ly = 255;
    out->touches = 0; out->touch_u = 0; out->touch_v = 0;
    /* what the engine really gets, once a second while something is held */
    if (out->lx != 128 || out->ly != 128 || out->rx != 128 || out->ry != 128 || out->buttons) {
        static uint64_t last;
        uint64_t now = SDL_GetTicksNS();
        if (now - last > 1000000000ull) {
            last = now;
            android_log("pad: lx=%u ly=%u rx=%u ry=%u buttons=0x%x", (unsigned)out->lx, (unsigned)out->ly,
                        (unsigned)out->rx, (unsigned)out->ry, out->buttons);
        }
    }
}

int plat_focus(void) { return g_focus; }
int plat_focus_pause(void) { return 0; }
void plat_window_title(const char *utf8) { if (g_win && utf8) SDL_SetWindowTitle(g_win, utf8); }

void plat_cursor_load(int shape, const char *path) { (void)shape; (void)path; }
int plat_cursor_load_exe(int shape, const char *exe_path, int resource) { (void)shape; (void)exe_path; (void)resource; return 0; }
const char *plat_kept_cursors_dir(void) { return ""; }
int plat_cursor_show(int visible, int shape) { (void)shape; if (visible) SDL_ShowCursor(); else SDL_HideCursor(); return 1; }

void plat_mouse(PlatMouse *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->present = 1;
    out->x = g_mouse_x; out->y = g_mouse_y;
    out->inside = g_mouse_inside;
    out->buttons = g_mouse_buttons;
    out->wheel = g_mouse_wheel;
    out->dx = g_mouse_dx; out->dy = g_mouse_dy;
    g_mouse_dx = 0; g_mouse_dy = 0; g_mouse_wheel = 0;
}
int plat_mouse_warp(int x, int y) { if (g_win) { SDL_WarpMouseInWindow(g_win,(float)x,(float)y); g_mouse_x=x; g_mouse_y=y; return 1; } return 0; }
void plat_mouse_capture(int on) { if (g_win) SDL_SetWindowRelativeMouseMode(g_win, on ? true : false); }

void plat_keys(unsigned char down[256]) {
    int n;
    if(!down) return;
    memset(down,0,256);
    n = 256 < (int)sizeof(g_keys) ? 256 : (int)sizeof(g_keys);
    memcpy(down,g_keys,(size_t)n);
    /* SDL scancodes -> DIK keyboard scancodes read by game/controls.c (DirectInput numbering).
       Arrow keys work for keyboard-bound Steer Left/Right; pad lx/buttons are separate. */
    if (g_keys[SDL_SCANCODE_LEFT])  down[203] = 1; /* DIK_LEFT */
    if (g_keys[SDL_SCANCODE_RIGHT]) down[205] = 1; /* DIK_RIGHT */
    if (g_keys[SDL_SCANCODE_UP])    down[200] = 1; /* DIK_UP */
    if (g_keys[SDL_SCANCODE_DOWN])  down[208] = 1; /* DIK_DOWN */
    if (g_keys[SDL_SCANCODE_RETURN]) down[28] = 1; /* DIK_RETURN */
    if (g_keys[SDL_SCANCODE_ESCAPE]) down[1] = 1;  /* DIK_ESCAPE */
    if (g_keys[SDL_SCANCODE_SPACE]) down[57] = 1;  /* DIK_SPACE */
    if (g_keys[SDL_SCANCODE_BACKSPACE]) down[14] = 1; /* DIK_BACK */
    if (g_keys[SDL_SCANCODE_LALT]) down[56] = 1; /* DIK_LMENU (default Shift Up) */
    if (g_keys[SDL_SCANCODE_RALT]) down[184] = 1; /* DIK_RMENU (default Shift Down) */
    if (g_keys[SDL_SCANCODE_LSHIFT]) down[42] = 1; /* DIK_LSHIFT */
    if (g_keys[SDL_SCANCODE_LCTRL]) down[29] = 1; /* DIK_LCONTROL */
}
void plat_keyboard_flags(int flags) { (void)flags; }
int plat_keyboard_language(void) { return 0; }
int plat_key_char(unsigned code, int language) { (void)code; (void)language; return 0; }

int plat_text_start(const char *title, const char *initial, int max_len) {
    (void)title; g_text_active = 1; g_text_done = PLAT_TEXT_RUNNING;
    snprintf(g_text_buf,sizeof(g_text_buf),"%s", initial?initial:"");
    g_text_max = max_len > 0 && max_len < (int)sizeof(g_text_buf) ? max_len : (int)sizeof(g_text_buf)-1;
    /* TASK036: a real EditText overlay so Gboard attaches. 0: the port's ABCD keyboard. */
    g_text_overlay = overlay_show(g_text_buf, g_text_max);
    return g_text_overlay;
}
int plat_text_poll(char *out, size_t cap) {
    if (g_text_overlay) {
        int st = overlay_state();
        if (st == 1) return PLAT_TEXT_RUNNING;
        if (st == 2 || st == 3) {
            char t[512];
            overlay_text(t, sizeof(t));
            if (st == 2) snprintf(g_text_buf, sizeof(g_text_buf), "%s", t);
            g_text_overlay = 0; g_text_active = 0;
            if (out && cap) snprintf(out, cap, "%s", g_text_buf);
            return st == 2 ? PLAT_TEXT_ENTER : PLAT_TEXT_CANCEL;
        }
        g_text_overlay = 0; g_text_active = 0;
    }
    if (out && cap) snprintf(out,cap,"%s",g_text_buf);
    if (!g_text_active) {
        if (g_win) SDL_StopTextInput(g_win);
        return g_text_done ? g_text_done : PLAT_TEXT_ENTER;
    }
    return PLAT_TEXT_RUNNING;
}
void plat_text_cancel(void) {
    if (g_text_overlay) { overlay_cancel(); g_text_overlay = 0; }
    g_text_active = 0; g_text_done = PLAT_TEXT_CANCEL;
    if (g_win) SDL_StopTextInput(g_win);
}

void plat_joy_enumerate(void) { /* virtual touch controller exposed as slot 0 */ }
int plat_joy_info(int slot, PlatJoyInfo *out) {
    int i;
    if (out) memset(out, 0, sizeof(*out));
    if (slot != 0 || !out) return 0;
    snprintf(out->name, sizeof(out->name), "%s", "Android Touch");
    out->buttons = 16;
    out->hats = 1;
    out->axes = (1u << PLAT_AXIS_X) | (1u << PLAT_AXIS_Y) | (1u << PLAT_AXIS_RX) | (1u << PLAT_AXIS_RY);
    for (i = 0; i < PLAT_JOY_AXES; i++) { out->range_min[i] = 0; out->range_max[i] = 65535; }
    out->ffb = 0;
    out->actuators = 0;
    return 1;
}
int plat_joy_state(int slot, PlatJoyState *out) {
    int i;
    if (out) memset(out, 0, sizeof(*out));
    if (slot != 0 || !out) return 0;
    for (i = 0; i < PLAT_JOY_HATS; i++) out->hat[i] = PLAT_HAT_CENTRED;
    for (i = 0; i < PLAT_JOY_AXES; i++) out->axis[i] = 32768;
    /* proportional steering from touch wheel/slider */
    if (g_touch_steer_set) {
        int v = 32768 + (int)(g_touch_steer * 32767.0f);
        if (v < 1) v = 1; /* 0 means "axis missing" in controls.c */
        if (v > 65535) v = 65535;
        out->axis[PLAT_AXIS_X] = v;
    }
    if (g_axis_set[1] || g_axis_set[2]) {
        float throttle = g_axis_set[1] ? g_axis[1] : 0.0f;
        float brake = g_axis_set[2] ? g_axis[2] : 0.0f;
        if (throttle < 0.0f) throttle = 0.0f; if (throttle > 1.0f) throttle = 1.0f;
        if (brake < 0.0f) brake = 0.0f; if (brake > 1.0f) brake = 1.0f;
        {
            float v = throttle - brake;
            int y = 32768 - (int)(v * 32767.0f);
            if (y < 1) y = 1; if (y > 65535) y = 65535;
            out->axis[PLAT_AXIS_Y] = y;
        }
    }
    if (g_touch_look_set) {
        int rx = 32768 + (int)(g_touch_look_x * 32767.0f);
        int ry = 32768 + (int)(g_touch_look_y * 32767.0f);
        if (rx < 1) rx = 1; if (rx > 65535) rx = 65535;
        if (ry < 1) ry = 1; if (ry > 65535) ry = 65535;
        out->axis[PLAT_AXIS_RX] = rx;
        out->axis[PLAT_AXIS_RY] = ry;
    }
    out->buttons = 0;
    return 1;
}
int plat_joy_sample(int slot, PlatJoyState *out) { return plat_joy_state(slot,out); }
int plat_joy_can_sample(void) { return 1; }
int plat_joy_xpad(int slot, PlatJoyState *rest) { (void)slot; if(rest){ memset(rest,0,sizeof(*rest)); for(int i=0;i<PLAT_JOY_HATS;i++) rest->hat[i]=PLAT_HAT_CENTRED; rest->axis[0]=rest->axis[1]=rest->axis[2]=rest->axis[3]=32767; } return 0; }
int plat_joy_memory(const char *path) { (void)path; return 1; }
void plat_joy_memory_save(void) { }

int plat_ffb_device(int slot, int gain) { (void)slot;(void)gain; return 0; }
int plat_ffb_device_info(int slot, PlatFfbDeviceInfo *out) { (void)slot; if(out) memset(out,0,sizeof(*out)); return 0; }
void plat_ffb_actuators(int slot, int on) { (void)slot; (void)on; }
int plat_ffb_create(const PlatFfbEffect *e) { (void)e; return -1; }
int plat_ffb_update(int handle, const PlatFfbEffect *e) { (void)handle; (void)e; return -1; }
int plat_ffb_start(int handle, int iterations) { (void)handle; (void)iterations; return -1; }
void plat_ffb_stop(int handle) { (void)handle; }
void plat_ffb_free(int handle) { (void)handle; }
void plat_ffb_release(int slot) { (void)slot; }
long plat_ffb_last_result(void) { return 0; }
void plat_ffb_leds(int slot, float rpm, float rpm_first, float rpm_red) { (void)slot;(void)rpm;(void)rpm_first;(void)rpm_red; }
void plat_ffb_record_settings(PlatFfbRecordSettings *out) { if(out) memset(out,0,sizeof(*out)); }

int plat_ttf_atlas(const char *face, int points, int weight, int w, int h, int last, PlatTtfAtlas *out) {
    (void)face;(void)points;(void)weight;(void)w;(void)h;(void)last; if(out) memset(out,0,sizeof(*out)); return 0;
}
