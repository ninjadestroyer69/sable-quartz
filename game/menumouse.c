/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "menumouse.h"

/* spec_pc_video 9.8.1: the event of the frame, button by button, each block replacing the one before (left, middle,
   right, wheel); the double-click's clock counts every frame and starts again at each left press; the time held counts
   only the frames of a left button held, the widgets reading it before this frame is added. */

void menumouse_reset(MenuMouse *m, unsigned buttons) {
    m->buttons = buttons;
    m->since_press = 0.0f;
    m->held = 0.0f;
    m->held_sum = 0.0f;
}

MenuMouseEvent menumouse_event(MenuMouse *m, unsigned buttons, int wheel, float dt) {
    MenuMouseEvent ev;
    unsigned was = m->buttons;
    m->since_press += dt;
    if (!(buttons & MM_LEFT)) {
        ev = (was & MM_LEFT) ? MM_RELEASE : MM_IDLE;
    } else if (was & MM_LEFT) {
        ev = MM_HELD;
    } else {
        ev = m->since_press <= 0.55f ? MM_DOUBLE : MM_PRESS;
        m->since_press = 0.0f;
    }
    if (buttons & MM_MIDDLE) ev = (was & MM_MIDDLE) ? MM_MIDDLE_HELD : MM_MIDDLE_PRESS;
    else if (was & MM_MIDDLE) ev = MM_MIDDLE_RELEASE;
    if (buttons & MM_RIGHT) ev = (was & MM_RIGHT) ? MM_RIGHT_HELD : MM_RIGHT_PRESS;
    else if (was & MM_RIGHT) ev = MM_RIGHT_RELEASE;
    if (wheel) ev = wheel > 0 ? MM_WHEEL_UP : MM_WHEEL_DOWN;
    m->buttons = buttons;
    m->held = m->held_sum;
    m->held_sum = ev == MM_HELD ? m->held_sum + dt : 0.0f;
    return ev;
}

int menumouse_list_repeat(float held) {
    return held > 0.25f;
}

int menumouse_spin_repeat(float *t, float dt) {
    float d;
    int n;
    *t += dt;
    if (*t < 0.85f) return 0;
    d = *t - 0.75f;
    *t -= 0.5f * d;
    n = (int)(2.0f * d);
    if (n < 1) n = 1;
    if (n > 5) n = 5;
    return n;
}
