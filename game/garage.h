/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The vehicle's garage (spec_garage_moniteur): one garage object of 105 settings (57 general, 12 per wheel) built
   from the player's vehicle files, its rules, its texts, the .svm setup files and the monitor's garage pages
   (APP_SPINBOX_GARAGE_*, APP_SLIDER_GARAGE_*, APP_TEXTVALUE_GARAGE*, setup lists and buttons). The physics receives
   the setup only through the .svm format (tempGarage.svm) and the phys_setting_* API. */
int garage_owns(const char *kind);
int garage_is_spinner(const char *kind);
int garage_is_slider(const char *kind);
/* 0 hides a widget (nav_widget_state): every garage control is drawn (a locked or single-step value stays on screen);
   Accept of the save dialog is hidden while the name is empty. */
int garage_visible(const char *kind);
/* 1 when the arrows change the setting (a neighbour step survives the rules, spec 3.9). */
int garage_spin_live(const char *kind);
/* GarageDisplayFlags caption. Returns 0 to keep the OSC caption. */
int garage_caption(const char *kind, char *out, size_t cap);
void garage_spin_text(const char *kind, char *out, size_t cap);
void garage_spin_step(const char *kind, int dir);
/* The gear window of a car of more than seven forward gears (the engine's extension, manual "More than seven forward
   gears (an extension of the engine)"): the page's seven gear spinners show seven gears in turn, the list scrolled by
   the wheel, the pad, the keyboard and a scroll bar drawn beside them (apps.c). garage_gear_row: 1..7 for the spinners
   GEARONE..GEARSEVEN, else 0; garage_gear_shown: the gear such a spinner shows now (its row on a car of seven gears or
   fewer); garage_gear_window: the first gear shown less one and the number of gears, 1 when the list scrolls;
   garage_gear_scroll: moves the window by delta gears, held to the car's gears, 1 when it moved. */
int garage_gear_row(const char *kind);
int garage_gear_shown(const char *kind);
int garage_gear_window(int *top, int *count);
int garage_gear_scroll(int delta);
float garage_slider_get(const char *kind);
void garage_slider_set(const char *kind, float fraction);
/* The basic sliders take the mouse and the arrows (sub_4C0010, sub_4C0110, sub_4C00D0: every setting free, not a fixed
   setup nor parc ferme); otherwise they are greyed. */
int garage_slider_live(void);
/* The basic sliders' text each frame (sub_4BFF80): while the setup is not the sliders' own (the garage's Custom flag,
   byte_B23880: set at a load, a setting changed by hand; cleared by a slider's press, sub_5B8C10) the translated
   "Custom", no thumb and the widget's value 0.5 (returns 1); otherwise no text and the thumb (returns 0). */
int garage_slider_text(const char *kind, char *out, size_t cap);
/* Read-outs, Current: / Default: and the save name; returns 0 when the kind is not a garage text. */
int garage_text(const char *kind, char *out, size_t cap);
void garage_factory_defaults(void);
/* The gear chart of the GENERAL page (spec_garage_moniteur 5.7): origin and 100-unit top point (the widget's first two
   Offset_Pairs), the frame's right edge, in menu units. */
void garage_draw_gears(int ox, int oy, int tx, int ty, int right);

/* The player's folder: <own root>/UserData/<player> (Settings, tempGarage.svm, FavoriteAndFixedSetups.gal), the own
   root being the platform's folder of the port's UserData for the game folder root (plat_own_root: root itself on the
   Vita, run/ on PC); header: the engine's header line of its text files (profile_header_line), heading the .gal. */
void garage_set_player(const char *root, const char *player, const char *header);
/* The player's vehicle for the .svm header: its .veh, VehicleClassSetting (the VEH Classes), and each upgrade type
   with its number of levels, in the upgrade file's order. */
void garage_set_vehicle(const char *veh_path, const char *veh_class, const char *const *types, const int *level_counts, int n);
/* A track of the mod's list (the game's track list, sub_5BBFF0): its GDB and its SettingsFolder as the GDB writes it
   ("" without one: then its name, the GDB's file name in capitals). */
typedef struct GarageTrack {
    const char *gdb;
    const char *folder;
} GarageTrack;
/* What the garage asks the menus: the player vehicle's classes as the .gal files them (sub_4786C0: the VEH Classes
   without the classes of its upgrade file, then the class its installed upgrades score), and the mod's tracks (up to
   cap; returns the count). */
void garage_set_sources(const char *(*vehicle_classes)(void), int (*tracks)(GarageTrack *out, int cap));
/* Every frame: a session that becomes active is a new arrival on the track (the garage object is built from the
   vehicle's files, the favourite setup loaded, the Settings folders made); while driving, the tyre temperatures and
   pressures are recorded. session_kind: the game's numbering (0 test day, 1 to 4 practice, 5 qualifying, 6 warmup,
   7 race). */
void garage_frame(int session_active, int driving, int race_session, int session_kind);
/* FavoriteAndFixedSetups.gal written as the game writes it with the player file (sub_45C3B0 calls sub_5BA960). */
void garage_gal_save(void);
/* The garage's last journal line ("prof garage: ..."), "" when none; cleared when read. */
const char *garage_take_log(void);
/* Test word "tyrelist": the front compound's texts, one for each step of the garage's spinner. */
int garage_test_compounds(char *out, size_t cap);
/* The garage object built again from the loaded vehicle (harness, and new arrivals). */
void garage_arrive(void);
/* The settings the session lets the player change on board (the game's adjustment mask: 0x20 brake bias, 0x80 boost). */
int garage_adjust_mask(void);
/* Leaving the garage to drive: tempGarage.svm is written, and the car is prepared from it (spec 7.1). */
void garage_prepare_car(void);
/* The garage rules on the physics' own settings of the vehicle being read (physics.c, end of the reading). */
void garage_rules_vehicle(void);

/* Setup files (spec 6): the folders of UserData/<player>/Settings and the .svm of the picked folder. */
int garage_folder_count(void);
const char *garage_folder_name(int index);
int garage_folder_picked(void);
void garage_pick_folder(int index);
int garage_file_count(void);
/* Row text: name, tab, "[n]" (upgrade types that differ) or "N/A" (another class). */
const char *garage_file_row(int index);
int garage_file_picked(void);
void garage_pick_file(int index);
/* Relevant Setups Only (the All / Vehicle button). */
int garage_relevant_only(void);
void garage_set_relevant_only(int on);
/* The picked setup dragged by the mouse and dropped on folder index of the list (a copy there under its name), or on
   Delete (removed without the question): 1 when a file changed. */
int garage_drop_folder(int folder, const char *name);
int garage_drop_delete(void);
/* Buttons the garage owns (Load, Assign, Defaults): 1 when handled. */
int garage_click(const char *kind);
/* Buttons that also follow their OSC page (Save, Delete): their side effect. -1 cancels the OSC actions (Save of an
   existing file opens the overwrite question instead). */
int garage_button(const char *kind);
/* A page shown: the save dialog takes its proposed name, the setups page reads its folders again. */
void garage_page_shown(const char *page_name);
/* Left / right on the save name box. */
void garage_name_step(int dir);
/* Message for the monitor's message line ("Factory Defaults Loaded"), cleared when read. */
const char *garage_take_message(void);

/* The FOLDERS list's row as the game draws it: the current track's folder with "*", the received setups' folder with
   " [n]" (its setup files); the folder's own name otherwise (garage_folder_name). */
const char *garage_folder_text(int index);

/* Setups from the network (spec_multijoueur 6.3; net.c): the current garage setup as the .svm text the garage writes
   (malloc'd; 0 without the player's car in the garage); a setup another player sent written as the game writes it,
   Settings/Received/<base><NN>.svm, NN the first free of 01 to 99 (1 written, its path); the received setups' files
   removed (Keep Received Setups' end of them: the number removed). */
char *garage_setup_text(void);
int garage_received_save(const char *base, const char *text, char *path, size_t cap);
int garage_received_clear(void);
/* The fixed setups on the network (spec_multijoueur 6.3, spec_garage_moniteur 3.8; sub_5BC880): the game holds a garage to
   the FreeSettings only on a server with Fixed Setups (garage_net_fixed: its own car keeps its favourite, the .gal's
   fixed setup) and on a client that has the server's fixed setup (garage_fixed_hold: its text, already read by
   netsvm_check, loaded at once over the car's factory setup and again at each arrival on the track, "<Fixed Setup>" as
   the current setup; 0 lets it go, as the session's end does). Off line nothing holds the garage. */
void garage_net_fixed(int server_rule);
int garage_fixed_hold(const char *text);

/* Harness: index 0..104 of the garage object, its line label, text and arrows. 0 past the end. */
int garage_line(int index, char *label, size_t lcap, char *text, size_t tcap, int *live);
/* The .svm text the garage would write (malloc'd). */
char *garage_svm_text(void);
/* The menu themes (game.setup): line index's value as a step of its setting (cur of count, factory the factory
   setting's step) and whether the vehicle has it. 0 past the end. */
int garage_line_set(int index, int *cur, int *count, int *factory, int *present);
/* Loads a .svm file into the garage object as the Load button does; 0 when refused. */
int garage_load_file(const char *path);
/* An AI car's setup (sub_5B91C0): the .svm read in setting mode over the factory setup of the vehicle the physics is
   reading, its steps given to that vehicle's settings (physics.c applies them); 0 when unreadable or refused. */
int garage_vehicle_setup(const char *path);
/* The setup assigned to the track and a vehicle class (the fixed setups, sub_5BBAD0): its path, 0 without one. */
int garage_fixed_setup(const char *veh_class, char *out, size_t cap);
