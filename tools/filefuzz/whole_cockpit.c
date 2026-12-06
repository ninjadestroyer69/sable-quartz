/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The fuzz target of the cockpit information (a car's cockpit INI: the eye point, the mirror, the digital readouts,
   the gauges' keys), cockpit.c itself built into tools/filefuzz (build.py's stubs answer the drawing). */
#include "../../game/cockpit.c"

int ff_cockpit(const char *text) {
    cockpit_reset();
    cockpit_parse(text);
    cockpit_reset();
    return 1;
}
