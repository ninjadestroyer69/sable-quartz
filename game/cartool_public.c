/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Car Tool's public piece (cartool.h; docs/CAR_TOOL.md; PORTING "Car Tool (the port's own)"): Car Tool is a closed
   program of Open-rFactor's releases, cartool.exe beside rfpc.exe, opened by the launcher's Tools page (the author's
   decision of 5 December 2026). rfpc.exe and the Vita link this file instead of Car Tool's own (cmake/sources.cmake,
   RFV_SOURCES_CARTOOL_PUBLIC): the interface main.c calls, with Car Tool absent. +cartool, +wipertool and the test word
   wtscript= say so once in the log, and the game goes on as without them. */
#include "cartool.h"
#include "wipertool.h"

#include "glview.h"

/* the wipers' module, named only: +wipertool gives it to cartool_start */
const CarToolModule g_wiper_module = {.name = "Wipers", .line = ""};

static int g_said;

static void absent(void) {
    if (g_said) return;
    g_said = 1;
    glview_log("cartool: Car Tool is not in this program: it comes with Open-rFactor's releases (cartool.exe), opened by "
               "their launcher's Tools page");
}

int cartool_start(const char *rfm, const char *veh, const char *track, const CarToolModule *module) {
    (void)rfm;
    (void)veh;
    (void)track;
    (void)module;
    absent();
    return 0;
}

int cartool_studio(void) {
    return 0;
}

int cartool_studio_frame(const UiKeys *keys) {
    (void)keys;
    return 0;
}

int cartool_typing(void) {
    return 0;
}

void cartool_race_car(char *rfm, size_t rcap, char *veh, size_t vcap) {
    if (rfm && rcap) rfm[0] = 0;
    if (veh && vcap) veh[0] = 0;
}

int cartool_on(void) {
    return 0;
}

void cartool_input(RaceInput *in) {
    (void)in;
}

void cartool_frame(void) {
}

void cartool_script(const char *name) {
    if (name && name[0]) absent();
}
