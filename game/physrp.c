/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The re-simulation's copy of the player's physics (physrp.h): physics.c compiled once more, its names renamed
   (physrp_names.h) and its questions to the rest of the game answered by netreplay.c's functions or by the track's
   queries that write nothing. */
#include "physrp_names.h"

#define settings_value rp_settings_value
#define port_value rp_port_value
#define port_on rp_port_on
#define water_present rp_water_present
#define water_depth rp_water_depth
#define water_surface_present rp_water_surface_present
#define water_surface_wet rp_water_surface_wet
#define track_ground track_ground_mt
#define track_ground_any track_ground_any_mt
#define track_height rp_track_height
#define track_triggers rp_track_triggers
#define track_trigger_cuts rp_track_trigger_cuts
#define garage_rules_vehicle rp_garage_rules_vehicle
#define garage_vehicle_setup rp_garage_vehicle_setup

#include "physics.c"
