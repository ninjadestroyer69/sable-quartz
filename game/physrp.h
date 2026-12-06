/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The re-simulation's copy of the player's physics (multiplayer: netreplay.c; docs/MULTIPLAYER.md, "Cheating: the
   re-simulation"; manual, "Multiplayer: the re-simulation"). physrp.c and physrp_mb.c compile physics.c and mbody.c
   once more, every name they give the rest of the program renamed with rp_ before it (physrp_names.h, written by
   tools/gen_physrp.py): the copy's car, multibody, tables, aids and settings are its own, in the build's precision, and
   nothing it does reaches the game's simulation. Its questions to the rest of the game are answered here without
   touching the game: the player file's keys and the port's choices from the client's window (netreplay.c), the track's
   ground and walls by the queries that write nothing (track_ground_mt, track_ground_any_mt, track_surface_mt, the
   walls' query given), no standing water, no trigger, no garage rule (the client's setup is given whole). Main thread
   only. */

#include "physics.h"
#include "port.h"
#include "track.h"

/* The questions answered for the copy (netreplay.c). */
float rp_settings_value(const char *key, float fallback);
float rp_port_value(PortChoice c);
int rp_port_on(PortChoice c);
int rp_water_present(void);
float rp_water_depth(float x, float z);
int rp_water_surface_present(void);
float rp_water_surface_wet(float x, float z);
int rp_track_height(float x, float z, float y_hint, float *y, float normal[3]);
int rp_track_triggers(const float a[3], const float b[3]);
int rp_track_trigger_cuts(const float s[3], const float (*ends)[3], int n, int want, TrackTriggerCut out[TRIGGER_N]);
int rp_garage_vehicle_setup(const char *path);
void rp_garage_rules_vehicle(void);

/* The copy's own functions netreplay.c calls (physics.h's, renamed). */
int rp_phys_load_body(const char *veh_path, int body);
void rp_phys_set_track(const char *gdb_path);
void rp_phys_set_upgrade_code(const char *veh_path, int ai, const unsigned char *code);
void rp_phys_set_track_mults(float player_tire_wear, float player_fuel_mult);
void rp_phys_set_drafting(const float v[7], unsigned mask);
void rp_phys_set_track_query(PhysTrackQuery q);
void rp_phys_set_line(const PhysLine *line);
void rp_phys_set_part_model(const PhysPartModel *m);
void rp_phys_set_rivals(const PhysRival *r, int n);
void rp_phys_set_ballast(float kg, int player);
void rp_phys_set_general_pass(int (*hook)(float t_into_call));
void rp_phys_set_wake(const float a[3], const float b[3]);
int rp_phys_setting_count(void);
PhysSetting *rp_phys_setting(int index);
void rp_phys_apply_settings(void);
void rp_phys_place(const float pos[3], float yaw);
void rp_phys_step(const PhysInput *in, float dt);
int rp_phys_take_impact(PhysImpact *out);
int rp_phys_rp_bytes(void);
unsigned long long rp_phys_rp_sig(void);
int rp_phys_rp_take(void *out, int cap);
int rp_phys_rp_give(const void *in, int bytes);
void rp_phys_rp_env_give(const PhysRpEnv *e);
unsigned rp_phys_rp_draws(void);
int rp_phys_rp_broken(void);
void rp_phys_rp_pose(float pos[3], float rot[9], float vel[3]);
int rp_phys_rp_field_line(int offset);
int rp_phys_rp_give_line(void);
