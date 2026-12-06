/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "menu.h"
#include "nav.h"

/* Before apps_init: start on that profile instead of the first one (made when missing): the dedicated server's
   DedicatedServer, or the one its +profile names (main.c's "+dedicated"). */
void apps_profile_want(const char *name);
int apps_init(const char *root, const char *ui_dir, const Menu *menu);
/* Port measure of apps_init's parts, one log line. */
void apps_init_timing(char *out, size_t cap);
/* Test only: the first visible car owned (1) or not (0) becomes the menu's car; the career pages' state on one line. */
void apps_test_pick(int owned);
void apps_test_line(char *out, size_t cap);
/* 1 when there is no profile yet (no *.PLR under UserData): the menus open FIRST_PROFILE_PAGE (sub_4EA230). */
int apps_first_start(void);
/* The profile's series at the start (modfs.h modfs_select, before the menus read their files): the full path of the rFm
   the first profile's Game Description names under GamesDir ("" none). */
void apps_start_series(const char *root, char *out, size_t cap);
/* A test run's seed of the game's generator, taken at every mod's load instead of the clock (gamerand.h). */
void apps_test_seed(unsigned seed);
/* Entering the menus (start, end of a session): a vehicle the player may not drive (the rFm's DriveAnyUnlocked) gives
   way to an allowed one, with "Reverted to owned vehicle" / "Reverted to unlocked vehicle". */
void apps_menus_entered(void);
/* The seat or the mirror moved by the commands (spec_commandes 8): copied into the career's [VEHICLE] entry of that
   vehicle (Seat=(Aft,Up), Mirror=(Horizontal,Vertical)), written with the career. Main thread. */
void apps_career_seat(const char *veh_path, int mirror, float a, float b);
/* Gizmos whose content comes from game data or the player options rather than their OSC caption. */
int apps_owns(const char *kind);
int apps_is_list(const char *kind);
void apps_draw(const Gizmo *gizmo, int w, int h, int hover);
/* Returns 0 when the press is not on an active part, so overlapping gizmos can take it; otherwise 1, or -1 to skip the
   gizmo's OSC actions (the same rule as apps_button). */
int apps_click(const Gizmo *gizmo, int w, int h, int x, int y);
/* Touch drag: lists scroll, sliders follow the finger. start is 1 on the first sample. */
void apps_drag(const Gizmo *gizmo, int w, int h, int x, int y, int start);
void apps_scroll(const Gizmo *gizmo, int h, int rows);
/* The game's wheel on a list (spec_pc_video 9.4): one line, forward (dir -1) up; the vehicle and upgrade trees, the
   game's scroll boxes under its mouse, 32 units. */
void apps_wheel(const Gizmo *gizmo, int h, int dir);
/* The right button pressed on a widget (the game mouse): the session grid's lap table; 1 when it acted. */
int apps_right_press(const Gizmo *gizmo, int w, int h, int x, int y);
/* The game's mouse on these widgets (port choice ~Touch Gestures off; spec_pc_video 9.8): phase APPS_POINTER_PRESS,
   then _HELD at every frame the button stays down and _RELEASE, all to the widget pressed, wherever the cursor is; held
   is the time held before this frame (menumouse.h), dt the frame's time. At the press: 0 not on an active part (a
   gizmo under it may take the press), -1 taken without the OSC actions, 1 taken (a list, a spinner, a slider, a check
   box: it acted), APPS_POINTER_BUTTON a button of the classes: its action, apps_click, waits for a release over it. */
enum { APPS_POINTER_PRESS, APPS_POINTER_HELD, APPS_POINTER_RELEASE };
#define APPS_POINTER_BUTTON 2
int apps_pointer(const Gizmo *gizmo, int w, int h, int x, int y, int phase, float held, float dt);
/* The setup dragged with the mouse (spec_pages_osc T8): one is being dragged; its icon at the cursor; let go over the
   gizmo g (0 none). */
int apps_drag_active(void);
void apps_drag_draw(int x, int y);
void apps_drop(const Gizmo *gizmo, int w, int h, int x, int y);
/* The middle of row index of a list gizmo (tests): 0 when the row is not shown. */
int apps_list_row_point(const Gizmo *gizmo, int w, int h, int row, int *x, int *y);
/* A slider's track in the menus' space (tests): its left, top, right and bottom (pairs 0 and 1). */
void apps_slider_track(const Gizmo *gizmo, int *l, int *t, int *r, int *b);
/* D-pad up/down on the list under the cursor, or the page's first list; apps_list_move: on that list (a menu theme's,
   the list under its pointer), 1 when a row was picked. */
void apps_move(const Page *page, int x, int y, int delta);
int apps_list_move(const Gizmo *gizmo, int delta);
/* The GENERAL page's gear list of a car of more than seven forward gears (the engine's extension, manual "More than
   seven forward gears (an extension of the engine)"): 1 when (x, y) is over its gear spinners or its bar (the wheel,
   the pad and the keyboard then scroll it: garage_gear_scroll), 0 otherwise or when the car's gears do not scroll.
   apps_gear_bar_pointer: the game's mouse on its bar, as on a select box's (phases APPS_POINTER_*); at the press 1 when
   the bar took it. */
int apps_gear_list_at(const Page *page, int x, int y);
int apps_gear_bar_pointer(const Page *page, int x, int y, int phase, float held);
/* D-pad left/right on a spinner or slider. */
int apps_adjust(const Gizmo *gizmo, int dir);
/* What moves the widgets now ("mouse", "pad cross left/right", "pad A"...), for the log of the BASIC PAGE presets'
   changes; apps_spinner_heavy: a spinner whose change rewrites many settings at once (Basic Controls, Difficulty...). */
void apps_input_source(const char *source);
int apps_spinner_heavy(const Gizmo *gizmo);
void apps_frame(void);
const char *apps_message(void);
const char *apps_status(void);
/* Test log: the catalog scan (files, time, memory), then for each rFm the cars its filters show, by top category. */
void apps_catalog_report(void (*log)(const char *line));
/* Emulator test "feeltest": every accepted VEH's collision feelers (read from its HDV or generated from its race
   model), a line each and the totals; only: a part of the VEH path to test those alone ("" for all); parts ("parttest"):
   each piece the car can lose, its centring and what its damage reads. */
void apps_feeler_test(void (*log)(const char *line), const char *only, int parts);
/* Port tool, test word "matsurvey": every car the current series accepts, loaded as the showroom loads it, what its
   load made of its materials (spin_survey_end) in <port dir>/matsurvey.txt, then for each cause the cars it touches;
   only: a part of the VEH path to survey those alone ("" for all). log: the totals for log.txt. One car a call (a
   frame of the menus: the renderer gives back a model's memory at the frame's end); 0 once the survey is done. */
int apps_material_survey(void (*log)(const char *line), const char *only);
/* "matrace" with "matsurvey": each car's race model loaded after its showroom model, the meshes the load laid out in
   their instance's pose listed (spin_pose_report), its steering wheel in the cockpit's view (spin_wheel_report). */
void apps_material_survey_race(int on);
/* "matrain" with "matsurvey" (with "matrace" implied): each race model's rain on the cars (spin_rain_report), and the
   totals by cause; on 2 ("matrainonly") that alone, the showroom's model not loaded. */
void apps_material_survey_rain(int on);
/* "matfrom=N" with "matsurvey": the accepted cars before the N-th left out (a survey cut short, taken up again). */
void apps_material_survey_from(int n);
/* Port tool, test word "partsurvey": each distinct GEN of the cars the current series accepts (the VEH's folder and its
   Graphics= value), loaded as the showroom loads it, what became of its meshes (spin.h SpinPartSurvey) in
   <port dir>/partsurvey.txt, then for each cause the cars it touches; only: as apps_material_survey's. One car a call;
   0 once the survey is done. */
int apps_part_survey(void (*log)(const char *line), const char *only);
/* Port tool "carsurvey" (autotest.txt): every accepted VEH loaded as for a session, without texels or samples, under its
   series (its archive chosen): the files missing and where they were looked for, its lamps and mirrors, its sounds,
   cameras and log lines, a block a car in <port folder>/carsurvey.txt with the totals by cause. only: a part of the
   VEH path ("" all). */
void apps_car_survey(void (*log)(const char *line), const char *only);
/* Port tool "soundsurvey": every accepted car's sounds as its load reads them, <port folder>/soundsurvey.txt; all: every car
   the current series accepts, under it. */
void apps_sound_survey(void (*log)(const char *line), const char *only, int all);
/* Port tool "upsurvey": every accepted car's HDV merged with its upgrade levels as a session's load merges it (the player's
   levels, none installed; an AI's AIUpgradeClass), <port folder>/upsurvey.txt (tools/upsurvey_diff.py compares two runs). */
void apps_upgrade_survey(void (*log)(const char *line), const char *only);
/* Port tool "tracksurvey" ("tracksurvey=PART"): every track of the catalogue loaded and what its scene's reading made
   of it written to <port folder>/tracksurvey/ and tracksurvey.txt (track.h track_survey_write;
   tools/tracksurvey_diff.py). */
void apps_track_survey(void (*log)(const char *line), const char *only);
/* Test word "skin=NAME": the selected car's skin of that file name (without folder and extension) picked as a line of
   the list is; 0 when it has none. */
int apps_test_skin(const char *name);
/* Test log: the selected car's skins, the current one with its label and description, the lists' build times. */
void apps_skin_line(char *out, size_t cap);
/* Test only: open this series (its .rfm file name) for the run, without saving it as the profile's choice. */
int apps_test_series(const char *file);
/* Test only: the player's car for the run (its .veh file name, among the series' cars), without writing it to the
   profile or the career. */
int apps_test_vehicle(const char *file);
/* Test only (a join's "veh="): where the session reads that car's VEH (its path, size, SHA-256 and the archive it comes
   from: a server's copy, docs/MULTIPLAYER.md "Same name, other content"); 0 not in the catalogue. */
int apps_test_vehicle_source(const char *file, char *out, size_t cap);
/* "mpusedtest": a click on that car's team in the tree, then on its line of the vehicle list (their refusals of a car in
   use on the server included); 1 when it is the car chosen after them. apps_mp_used_chosen: 1 when the car chosen is
   another driver's on the server (~MP Used Cars). */
int apps_test_vehicle_click(const char *file);
int apps_mp_used_chosen(void);
/* Test script "upbuytest": the upgrade type of that name ('_' for a space) and its level picked on the upgrades page (its
   folder opened); 0 when the car's upgrade file has no such type or level. */
int apps_test_upgrade_pick(const char *type, int level);
/* The picked type and level: the credits, MoneySpent, the type's Incremental and ResaleValue, its installed and owned
   levels, the level's Price and the game's buy, sell and install tests with their messages. */
void apps_test_upgrade_line(char *out, size_t cap);
/* The career file read again from the disk: [CAREER] Money=, then the selected car's [VEHICLE] File=, MoneySpent= and
   UpgradeList: lines. 0 without a file. */
int apps_test_career_reread(char *out, size_t cap);
void apps_set_message(const char *text);

enum { APPS_REQ_NONE, APPS_REQ_LOAD_TRACK, APPS_REQ_DRIVE, APPS_REQ_PLAY_REPLAY };
/* Buttons that leave the menu system are handed to the main loop; reading clears the request. */
int apps_take_request(void);
/* The class action of a pressed button, before its OSC actions (championship season creation, resume, garage save,
   replay rename...). 0: the OSC actions follow (Do_Page, Run_Code, Do_Last_Page, SimulateClick); -1: they are skipped,
   the handler having opened another page itself (nav_open) or refused (spec_menus_seance_options 1.2). */
int apps_button(const char *kind);
/* The monitor's DRIVE button (APP_BUTTON_TOREALTIME): the car prepared from the garage's setup, then the drive asked of
   the main loop; the test word "redrive=T" presses it. */
void apps_test_drive(void);
/* Test word: the opponents' class filter for the run ("" gives the career's back); nothing is saved. */
void apps_test_filter(const char *classes);
/* Widget state this frame (WIDGET_SHOWN / DISABLED / HIDDEN, nav.h): the classes' update method of the game, which
   greys or hides a button when its action is impossible. Called by nav_widget_state for every drawn or pressed gizmo. */
int apps_widget_state(const Gizmo *g);
/* 1 when the career has a current season (CurSeasIndex names one of its seasons): RACE SEASON opens CAREER_PAGE_ONE. */
int apps_season_current(void);
/* Row r of the monitor's grid as shown (tab separated), 0 past the last row. */
int apps_monitor_line(int r, char *line, size_t cap);
/* Emulator test only: a press on row r of the monitor's grid; row r as the list shows it (standings or a driver's laps). */
void apps_grid_press(int r);
int apps_grid_line(int r, char *line, size_t cap);
const char *apps_track_path(void);
/* Emulator test only: pick the first visible track whose path or name contains this text. */
int apps_pick_track(const char *name);
/* Step 5, the dedicated server (spec_multijoueur 7.1): the series' tracks as its circuit list names them (the GDB's
   EventName, else its TrackName), by their place among the visible tracks; one picked by that place. */
int apps_track_count(void);
const char *apps_track_event(int i);
int apps_pick_track_at(int i);
/* the track picked now (its place among the visible tracks), -1 none */
int apps_track_pick(void);
/* The player's livery file (the current skin), 0 for the car's default. */
int apps_player_livery(char *out, size_t cap);
/* The mod's safety car (.veh path, folder, DefaultLivery). */
int apps_safety_car(char *path, size_t cap, char *dir, size_t dcap, char *livery, size_t lcap);
const char *apps_track_label(void);
const char *apps_vehicle_path(void);
/* Current rFm (series), or 0. */
const struct Rfm *apps_rfm(void);
/* The multiplayer (net.c): a client's field is the server's cars, none drawn (apps_net_field); a car of the session as
   the field's next entry (its VEH's file name, its driver, its upgrade code or 0), the entry's index or -1 when the VEH
   is not installed; the player's VEH file name and the series' rFm file name for the messages. */
void apps_net_field(int on);
int apps_net_entry_add(const char *veh_file, const char *driver, const unsigned char *code);
/* 1 when the VEH of that file name is installed. */
int apps_net_vehicle_known(const char *veh_file);
/* A track of the installed ones by its GDB's file name, whatever the series (a download's item, netdl.h). */
int apps_net_track_known(const char *gdb_file);
/* After a download added archives (netdl.h; the game reloads its track and vehicle lists after a transfer,
   spec_multijoueur 14): the mod archives mounted again, the series' list and the catalogue read again. */
void apps_net_lists_reload(void);
/* The multiplayer session's archives (protocol 21; modfs.h modfs_session, docs/MULTIPLAYER.md, "Same name, other
   content"): the server's archives, read first while the session lasts (n paths under Mods, each `each` bytes; n 0 the
   session over); views (protocol 22, nviews of them, modfs.h ModfsView): the player's archives read as the server's of
   their names; remount: a download added archives. The lists read again once when the reading changed. At the menus,
   while nothing loads. apps_net_session_on: 1 while a session's archives are read first. */
struct ModfsView;
void apps_net_session(const char *paths, size_t each, int n, const struct ModfsView *views, int nviews, int remount);
int apps_net_session_on(void);
/* The server's track (protocol 21): the visible track whose GDB's file name is the server's (its stem exactly, never a
   part of a name), the session's archive's first; 1 picked, 0 none. */
int apps_net_pick_track(const char *gdb_stem);
/* The folders of Mods offline only (modfs.h modfs_set_folders; the user's decision of 4 December 2026): online 1 (the
   multiplayer's mode, a server, a client) mounts the archives of Mods again without the folders and reads the lists
   again; the series in use only in a folder is then replaced (the profile keeps it) and the message given; online 0
   brings them back with the player's series. At the menus, while nothing loads (main.c). 1 when the lists were read
   again (a folder in Mods), 0 nothing changed (~Mod Folders 0, no folder, already so). */
int apps_mods_online(int online);
/* The series (its rFm file) only in a folder of Mods that no server can run (the message "This mod is a folder"), ""
   none: the player's offline series when the multiplayer took the folders away, or the profile's at the start of the
   dedicated server; cleared when the player chooses a series. */
const char *apps_mp_folder_series(void);
/* That VEH's path among the installed vehicles (the slot's car a co-driver loads, spec_multijoueur 6.2); 0 not there. */
int apps_net_vehicle_path(const char *veh_file, char *out, size_t cap);
/* The join accepted: CLIENT TEAM SELECT (the server's series' vehicles; its LOAD CIRCUIT loads the track), or
   NO_PLAYER_CARS_PAGE without any; 1 the team page is open. */
int apps_mp_team_select(void);
/* ~MP Used Cars (protocol 19): the server refused the car (another driver took it first), CLIENT TEAM SELECT open again:
   its refusal on the message line. "mpusedskip" (test): LOAD CIRCUIT not refused for a car in use. */
void apps_mp_used_refused(void);
void apps_mp_used_skip(int on);
/* The profile's Nationality as its index in the game's list of nationalities (the vehicle record's nationality,
   spec_multijoueur 9.4), 0 when it is not in the list. */
int apps_nation_index(void);
const char *apps_net_vehicle_file(void);
const char *apps_net_rfm_file(void);
/* The multiplayer's pages: the rules page's LOAD CIRCUIT asked a server (taken once), LOAD GAME's join awaited (clear: taken). */
int apps_mp_take_host(void);
int apps_mp_join_pending(int clear);
/* Step 5: a join started by main.c (a client joining its dedicated server again after the next circuit): the pages then
   follow it as LOAD GAME's. */
void apps_mp_join_begin(void);
/* Test scripts: the server list's row picked (as a press on it); 0 none there. */
int apps_mp_pick(int row);
/* The game folder (ux0:data/rfvita). */
const char *apps_root(void);
/* Car Tool's list of the cars (carlist.c): the catalogue of every installed VEH and the installed series. */
const struct Catalog *apps_catalog(void);
const struct RfmList *apps_rfm_list(void);

/* Replay page (REPLAY MINIMIZED): the .Vcr files of ReplayDir. apps_replay_pick selects one (re-reading the folder) and
   returns the count; apps_replay_describe gives its description on one line ('|' between lines); apps_replay_path the
   picked file. apps_replay_prepare, for PLAY REPLAY: the GDB of its track, our car's VEH, and the slots of the other
   cars found installed, which become the opponent field while the replay session is loaded. */
int apps_replay_pick(int index);
int apps_replay_describe(char *out, size_t cap);
const char *apps_replay_path(void);
int apps_replay_prepare(char *gdb, size_t gcap, char *veh, size_t vcap, int *player_slot, int *slots, int cap, int *n);
/* The picked replay's vehicles take the levels of the upgrade codes their entries record (sub_480A90;
   phys_set_upgrade_code), the player's entry as the player's car, the others as AI cars; the codes of before forgotten.
   Returns how many entries gave a code; log (when given) a line on each. */
int apps_replay_upgrade_codes(void (*log)(const char *line));
/* The replay's AI entry nth (the field's order): its upgrade code (8 bytes); 0 outside a replay's field. */
int apps_ai_upgrade_code(int nth, unsigned char *code);

/* The game mode (GAME_MODE_*, nav.h), set by the main loop every frame. */
void apps_set_game_mode(int mode);
/* The game mode the menus last gave (dword_755B88: 1 Testing, 2 Quick Race, 3 Race Weekend, 4 championship, 6 replay). */
int apps_get_game_mode(void);
/* Test words (autotest.txt): the mode of the run, for the menus and this module at once (the weekend's field is drawn in
   it, even when the load is asked in the same frame), the player file's Settings Type left as it is. */
void apps_test_game_mode(int mode);
/* Call when a page becomes current. */
void apps_page_shown(const Page *page);

/* Opponent page: class filter (Select All / None / Invert) and the cars that pass it, including AI_ONLY.
   The field size is the Opponents spinner, or Championship Opponents in a championship, capped by the rFm.
   0 when every class is off. */
void apps_ai_filter(int mode);
int apps_ai_count(void);
/* A new weekend's field, before the weekend is built (sub_472580): the season's entries in a championship, nothing for
   a private Test Day, else the game's draw of the mode's opponents (spec_carriere 4). */
void apps_weekend_field(void);
/* The kiosk's session without the local player's car ([AUTOLAUNCH] QuickRace, spec_petits_systemes 9): the draw does
   not take the player's vehicle (sub_472580 with byte_73476D = 0). */
void apps_set_no_player(int on);
/* The dedicated program (main.c, spec_multijoueur 7.4): no showroom car, the menus draw nothing. */
void apps_set_dedicated(int on);
/* Where the game's log lines go (main.c's log.txt). */
void apps_set_log(void (*fn)(const char *line));
/* A championship's weekend: the season's RaceSession to start at (0 outside), and its grid (slot 0 the player, 1 + d
   the entry d; CurrentGridPosition, 0-based); returns the slots. */
int apps_champ_first_session(void);
int apps_champ_grid(int *grid_of_slot, int cap);
/* Starting Pos 105 ("Selected Season"): the grid from the GDB's Qualifying list (slot 0 the player, 1 + d the entry d). */
int apps_season_grid(int *grid_of_slot, int cap);
/* Leaving a session of the championship (sub_4BDA30), before the session is unloaded: the race processed for the
   season, the player file and the career saved. Nothing outside a championship. */
void apps_champ_leave(void);
/* Test only ("champtest"): pick an rFm season by name with its first owned vehicle; the season in a line. */
int apps_test_season(const char *name);
void apps_test_career_save(void);
/* The game closed: the career written (the profile's general save). */
void apps_exit_save(void);
void apps_test_gains(void (*log)(const char *line));
void apps_champ_test_line(char *out, size_t cap);
/* The opponents' vehicle filter of the mode (the results' VehiclesAllowed). */
const char *apps_opponent_filter(void);
int apps_ai_car(int nth, char *label, size_t cap);
/* nth car in the opponent pool: vehicle label, team and first class. */
int apps_ai_info(int nth, char *name, size_t ncap, char *team, size_t tcap, char *cls, size_t ccap);
/* nth opponent's .veh folder and DefaultLivery. 0 when that car has no livery line. */
int apps_ai_paint(int nth, char *dir, size_t dcap, char *livery, size_t lcap);
/* nth opponent's .veh path. 0 when that row has none. */
int apps_ai_file(int nth, char *path, size_t cap);
/* A driver's Nationality from the talent files (DriversDir's .rcd, the first block of that name), "" without. */
int apps_driver_nationality(const char *driver, char *out, size_t cap);
/* The player's profile name and the selected vehicle's team and class. */
void apps_driver(char *name, size_t ncap, char *team, size_t tcap, char *cls, size_t ccap);
/* A line of the session's chat for the chat boxes (APP_SELBOX_MULTIPLAYERCHAT, sub_4BD200): its ARGB colour, 0 the font's. */
void apps_chat_add(const char *line, unsigned argb);
/* The career's credits, and an amount written as the game does ("12,345"). */
int apps_career_money(void);
/* A fine's or a disqualification's debit, at once (sub_46EE70): Money += round(-FineMoneyMult x x); the credits taken. */
int apps_career_debit(float x);
void apps_money_text(int value, char *out, size_t cap);
const char *apps_season_name(void);
/* Installed upgrade level of each UpgradeType of the selected vehicle (its career entry, else 0), in the upgrade
   file's order, as apps_frame reads them; types point into the menu's upgrade list. Returns the count. The physics
   merges these levels' HDV= lines into the HDV (spec_physique_inventaire 3.3). In a multiplayer session whose server
   has Fixed Upgrades, the levels of the class package the installed ones score (spec_multijoueur 9.4). */
int apps_upgrade_levels(const char **types, int *levels, int cap);
/* The upgrade code of the multiplayer's ready message (sub_52C6E0, spec_multijoueur 9.4): the owned car's installed
   levels, or with the server's Fixed Upgrades its class package's (its name in package, "" none); zeros for a car not
   owned. Returns 0 not owned, 1 the installed levels, 2 a class package. */
int apps_net_ready_code(unsigned char *code, char *package, size_t pcap);
/* Test word "mpeditgrid=T" (main.c): Edit Grid on the host's page; stage 0 the page opened and every car moved to the
   right pane (the order reversed), stage 1 its Accept; out says the panes and the grid. 1 done. */
int apps_test_editgrid(char *out, size_t cap, int stage);

/* ---- the menu themes' model (theme_api.c; port choice ~Menu Theme, docs/MODDING_THEMES.md) ----
   What a widget shows, as data, read through the functions its drawing and its press use: a theme draws the page its
   own way and acts through the same paths as the OSC page. */
enum { APPS_W_OTHER, APPS_W_LIST, APPS_W_SPINNER, APPS_W_SLIDER, APPS_W_CHECK, APPS_W_TIMELINE };
int apps_widget_class(const char *kind);
typedef struct AppsValue {
    int klass;      /* APPS_W_* */
    char text[96];  /* a spinner's or a slider's value as the page writes it (code page 850) */
    float share;    /* a slider's place, 0 .. 1 */
    int on;         /* a check box or a toggle */
    int locked;     /* shown but not changeable now (a session switch outside a weekend, a garage spinner held) */
} AppsValue;
int apps_widget_value(const Gizmo *g, AppsValue *v);
enum { APPS_ROW_TEXT, APPS_ROW_ITEM, APPS_ROW_FOLDER };
typedef struct AppsRow {
    const char *text; /* code page 850; columns separated by tabs */
    int depth, type, open, owned, selected, icon;
    unsigned color;   /* its own colour (RGBA8), 0 the font's */
} AppsRow;
/* The rows a list widget shows (all of them, as its drawing builds them), each given to row(ctx, r); the selected row,
   the first one shown and how many the widget shows. Returns the count, -1 when it is no list. */
int apps_list_model(const Gizmo *g, int w, int h, void (*row)(void *ctx, const AppsRow *r), void *ctx, int *selected, int *first, int *visible);
/* A press on that row (list_click's own: activate_row); 0 when the row takes none. */
int apps_list_activate(const Gizmo *g, int w, int h, int index);
/* The menu's car (the showroom's): its names, its career state (SHOWROOM_* of spin.h), its price and skins. */
typedef struct AppsCar {
    const char *label, *team, *classes, *category, *path, *number, *skin_label;
    int owned, state, price, unlock, allowed;
    int skins, skin; /* the car's skins, the current one (-1 none) */
} AppsCar;
int apps_car_model(AppsCar *c);
/* The skin before (-1) or after (+1) the current one, picked as the skin list picks a line. */
int apps_car_skin_step(int dir);
/* The selected track's picture of the menus for that Caption1 ("thmb.tga", "mini.tga": APP_PICTURE_TRACKDEPENDENT's rule). */
int apps_track_picture(const char *caption, char *out, size_t cap);
int apps_career_experience(void);
/* The menus' car's sheet (the vehicle page's <power>, <torque>, <mass>: phys_sheet with its installed upgrades when
   owned) and its VEH's Engine and Manufacturer. */
struct PhysSheet;
int apps_car_sheet(struct PhysSheet *out, char *engine, size_t ecap, char *maker, size_t mcap);
/* The menus' car in the career: its odometer (metres), the money spent on it, its selling price; 0 when not owned. */
int apps_car_owned(int *meters, int *spent, int *sell);
/* A field of its VEH ("FullTeamName", "TeamWins"...; "" without). */
const char *apps_car_field(const char *key);
/* The career's records by track and class (career_track_stats). */
struct CareerClassRecord;
void apps_track_records(void (*fn)(void *ctx, const char *track, const struct CareerClassRecord *rec), void *ctx);
/* Its upgrade types: each name, its installed level (0 not owned) and its levels' count. */
int apps_car_upgrades(const char **types, int *levels, int *counts, int cap);
const char *apps_player_name(void);
