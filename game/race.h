/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "track.h"

#include <stddef.h>

/* The commands of the game's controller file (controls.h CTL_COUNT; race.c checks they agree). */
#define RACE_COMMANDS 133

typedef struct RaceInput {
    /* A test word drives the car (forced): these four as it gives them, in place of the player's (stepin.h). */
    unsigned char forced;
    /* The keyboard's left Shift held (a fixed key of the game): the seat commands move the mirror (spec_commandes 8). */
    unsigned char lshift;
    /* The keyboard's Space pressed this frame (a fixed key of the game: "Press SPACE To Skip Formation Lap"); on the Vita
       the port's choice ~Skip Formation Pad: the rear touch pad. */
    unsigned char space;
    /* The mouse's move since the frame before, pixels (the free view's, spec_commandes 10.4; 0 without a mouse). */
    int mouse_dx, mouse_dy;
    float steer;    /* -1 left .. 1 right */
    float throttle; /* 0..1 */
    float brake;    /* 0..1 */
    float handbrake; /* 0..1 */
    float look_x;   /* -1..1 */
    float look_y;
    float look_yaw; /* rear look: pi while held */
    float look[6];  /* Look Left, Look Right, Look Up, Look Down, Look Roll Left, Look Roll Right: 0..1 */
    int driving_cameras; /* cycle the in-car views */
    int onboard_cameras;
    int swingman_camera;
    int tracking_cameras;
    int spectator_cameras;
    int headlights;
    int speed_limiter;
    int reset;
    int shift;      /* +1 up, -1 down */
    int select_gear; /* PHYS_NO_GEAR, 0 neutral, -1 reverse */
    int pit_request;
    int starter;
    int ignition;   /* the Ignition command: the switch turned over */
    /* Every command of the controller file this frame, in the file's order (controls.h CTL_*): its value 0..1 and the
       game's "pressed" byte by its read mode (spec_commandes 1.3). A command read once a frame (modes PRESS and REPEAT)
       counts on the frame's first step only, a HOLD one on every step (race_run_steps). The commands the race serves
       read here (car_commands in race.c and the lots that follow). */
    float cmd_value[RACE_COMMANDS];
    unsigned char cmd_on[RACE_COMMANDS];
} RaceInput;

/* The race weekend as the game mode and rFm set it up. */
typedef struct RaceWeekend {
    int test_day;     /* Practice mode: a single open session */
    int run[6];       /* Practice1..4, Qualify, Warmup ("Run Practice1" ... in the player file) */
    float minutes[6]; /* rFm Practice1Duration ... WarmupDuration */
    /* A multiplayer server's (spec_seances 3.1, spec_multijoueur 2): Multiplayer.ini's Practice 1 Time, Qualifying Time
       and Warmup Time in place of the GDB's practice 1, qualifying and warm-up minutes, Qualifying Laps of its laps; 0
       the GDB's */
    float mp_minutes[6];
    int mp_qual_laps;
    int finish_criteria; /* Race Finish Criteria: 0 % of the track's, 1 laps, 2 time, 3 laps and time */
    float race_length;   /* Race Length, fraction of the track's RaceLaps / RaceTime (criterion 0) */
    int race_laps;       /* Race Laps of the mode; then the race's laps (0 = no lap limit) */
    float race_minutes;  /* Race Time of the mode; then the race's minutes (0 = no time limit) */
    float pit_kph[2]; /* NormalPitKPH, RacePitKPH */
    int grid_slot;
    const struct Rfm *rfm; /* pit groups; may be 0 */    /* starting position, 0 = pole */
    /* A championship's weekend (spec_championnat 2.3, 2.5, 13 No. 11): it starts at the season's RaceSession (1-7);
       Run Practice1 and Run Warmup are not read, the qualifying and the warm-up always run; 0 outside. */
    int first_kind;
    /* The grid of the weekend's cars (0-based, slot 0 the player, 1 + d the AI entry d), 0 none: the season's
       CurrentGridPosition (sub_46D930). Read by race_load only. */
    const int *grid_of_slot;
    int grid_n;
} RaceWeekend;
/* A car of the session in the order of the game's vehicle slots (the ties of the points): the player first, or, in a
   championship, after the AI entries (spec_championnat 2.4). ai: -1 the player, else the AI index. Fills cars (SeasonCar,
   season.h) and returns the count. */
struct SeasonCar;
int race_season_cars(struct SeasonCar *cars, int *ai_of_car, int cap);
/* The session's "half done" mark (byte_9D4B82, spec_championnat 13 No. 5): a car at the line with half the session's laps
   (the first crossing without a lap limit), half the race's time after the green, the normal end, or the end simulated. */
int race_mid_session(void);
/* The kind of the session (RaceHud.session: 0 test day, 1-4 practice, 5 qualifying, 6 warm-up, 7 race). */
int race_session_kind(void);
/* Leaving a race of the championship (sub_4BDA30): while a car still runs, the rest of the race is simulated (before the
   green too: the whole race for the AI), then the player's car, never simulated, is marked finished. */
void race_leave_simulate(void);
/* The championship's and the career's hooks (apps.c): a session about to be left by Next Session for the next one
   (kinds as race_session_kind; the session's standings still readable). */
void race_set_next_hook(void (*fn)(int from_kind, int to_kind));
/* The career's hooks (apps.c): a session begins (its kind and the player's grid number), a session closes (the
   player's laps and best lap), the race is restarted (before it closes). */
void race_set_career_hooks(void (*start)(int kind, int grid), void (*close)(int kind, int laps, float best), void (*restart)(void));
/* The share of the session's driving the player did himself (+23576 / (+23576 + +23572)); -1 when the car never
   went above 1 m/s. */
float race_drive_share(void);
/* The distance the player car went in this weekend, m (MetersDriven). */
float race_weekend_distance(void);
/* The player's timed laps since the last call (the career's lap gains; disqualifications and fines debit it at once,
   apps_career_debit), grouped by the AIW's reference lap time of their line crossing: T[i] and count[i], cap groups at
   most; returns the groups. */
int race_take_timed_laps(float *T, int *count, int cap);

int race_load(const char *gdb_path, const char *veh_path, const RaceWeekend *weekend, TrackProgress progress, void *ctx);
const char *race_status(void);
/* The last pit box update (occupied PITBOXnn boxes, how many took a car's map, their memory); "" without one. */
const char *race_pitbox_note(void);
void race_unload(void);
int race_active(void);
void race_start_drive(void);
/* Monitor: 1 while its picture is shown; Triangle presses the next camera group's command. */
int race_monitor_visible(void);
void race_monitor_camera(void);
/* The monitor's frame: the rear look (Rear Look, or Look Left and Right with Alternate Rearlook Activation) on the
   watched car's cameras while the player is out of the car (spec_cameras 1.4). */
void race_monitor_look(int rear);
/* Test word "director": the automatic director armed from the session's start, 1 to 15 s (camera.h). */
void race_test_director(int on);
/* The five camera commands of the controller file (spec_cameras 1): Driving Cameras (cockpit, TV cockpit,
   nosecam), Onboard Cameras (the .cam's other LocalCams), Swingman Camera, Spectator Cameras (TrackingCams held
   still, the next one at each press), Tracking Cameras (TrackingCam and StaticCam picked by the car's position).
   The monitor's buttons call them. */
enum { RACE_CAMS_DRIVING, RACE_CAMS_ONBOARD, RACE_CAMS_SWINGMAN, RACE_CAMS_SPECTATOR, RACE_CAMS_TRACKING, RACE_CAM_GROUPS };
int race_camera_group(void);
int race_camera_group_ok(int group);
void race_camera_press(int group);
/* Emulator test only: force the start type (0 standing, 1 formation, 2 rolling). */
void race_test_start(int mode);
/* Test word "skipform" ("skipform=S"): the formation's Space pressed 2 s (S s) into it; below 0 none. */
void race_test_skip_formation(float after);
void race_stop_drive(void);
/* The server's Must Be Stopped and Forced Driving View (0..4) for the multiplayer's session (spec_multijoueur 8.7),
   applied on every machine, the host's too: the way back to the monitor and the driving views. */
void race_net_rules(int must_stop, int forced_view);
/* The passengers and the hot swaps (spec_multijoueur 6.2): the monitor riding a field car from its cockpit (-1 stops);
   a countdown's text in the message centre (part: the text's start, taken out first); the car handed over (the player
   leaves it without retiring, back to its garage: the slot's car is shown as a remote car from then on, net.c); the car
   taken (got in, then in motion where this machine shows it: its origin, axes and velocity, the pit lane's flag, the
   inner state of the driver's machine (0: none), its laps). */
void race_net_ride(int ai);
/* The player's car driven by the AI now. */
int race_player_ai(void);
void race_net_countdown(const char *part, const char *text);
void race_net_hand_car(void);
/* Test word "mppilot=V[,S]" (port tool, main.c): the player's car driven by a script along the AIW's dry line with the
   player's own commands (the car stays under the player's control, as a hot swap needs, spec_multijoueur 6.2): the
   steering by pursuit of a point ahead on the line, the speed held to V km/h at most and to what the line's curvature
   allows (10 m/s2 sideways, braking at 7 m/s2 before a turn), 50 km/h in the pit lane, the auto clutch and the throttle
   control aid at 3 for the run (main.c), the gears by the paddles (up past 93 %
   of the rev limit above 15 km/h a gear, down under half of it); standing on the brakes before a race's green. With S,
   outside a race, the car in its garage is first put standing on grid slot S (race_test_grid_put) 2 s after getting in,
   out of the pit lane. 1 when it drove this frame. A line every second in the log. */
int race_test_pilot(float vmax_kmh, int grid_slot, RaceInput *in);
/* The car's drivers on the network (spec_multijoueur 6.2: the vehicle's drivers are its participant's and its
   passengers', sub_532CE0): the pit menu's DRIVER line offers them; the first at the wheel. */
void race_net_drivers(const char (*names)[64], int n);
/* A stop's DRIVER line on a co-driver riding the car (sub_560670): the swap asked at the stop's end, read once by net.c
   (the co-driver's name and the session's clock of the swap); 0 none. */
int race_net_pit_swap(char *name, size_t cap, double *at);
/* The co-driver's machine loads the slot's car before it takes it (spec_multijoueur 6.2: sub_581220 makes the player's
   physics again from the slot's vehicle with that vehicle's own upgrade list): its VEH with the record's upgrade code in
   every reading (the physics, the race model and its cockpit, the sounds), its cameras, head and steering, the pieces
   that come off; the car in its garage, the player out of it. Main thread, at the monitor. 1 loaded or already loaded. */
int race_net_vehicle(const char *veh_path, const unsigned char code[8]);
/* A driver swap's scoring (spec_multijoueur 6.2, the game's class 5 subtype 4): the player's car's laps, lap open and its
   start, sector times, best and last laps, read on the driver's machine and given on the co-driver's (ai.h AiNetScore). */
struct AiNetScore;
/* The results' entry of the car handed over (to_player 0: the player's entry's laps to the field car ai's) or taken (1:
   the field car's to the player's entry, made first: a passenger had none), so the car keeps one entry with all its laps
   (the game's same vehicle). */
void race_net_results_take(int ai, int to_player);
void race_net_score_get(struct AiNetScore *o);
void race_net_score_set(const struct AiNetScore *s);
struct PhysInner;
int race_net_take_car(const float pos[3], const float rot[9], const float vel[3], int in_pits, const struct PhysInner *in, int laps);
int race_driving(void);
void race_update(const RaceInput *in, float dt);
/* The frame's steps of 1/60 s (race_update; presses on the first only), on whatever thread runs them (simthread.h). */
void race_run_steps(const RaceInput *first, int steps);
/* This frame's steps may run beside the drawing (simthread.h). */
int race_parallel_ok(const RaceInput *in);
/* The game draws every vehicle carried to the frame's game clock (sub_5A6500): lead is that clock past the end of the
   steps whose state is about to be read (the time not yet stepped). Set by the main loop before the views are prepared
   and before the steps (their effects read it too). */
void race_set_display_lead(float lead);
/* Test word "showlog": a line a frame on AI car 0's move as drawn and as the port carried it before. */
void race_test_showlog(int on);
/* Test word "hublog" (~Hub Damage, port.h): one line on a car's hubs as drawn now (car 0 the player's, 1 + i the AI car
   i): its wheelbase on each side and its tracks from the drawn wheels' centres, its wheels' spins, and each moved hub
   (shift, toe and camber, set, rubbing or locked). 0 when the car is not there. */
int race_test_hub_line(int car, char *out, size_t cap);
/* Test word "hubwatch": AI car ai while a hub of it is moved (its sets, its changes, the AI's line); 0 none. */
int race_test_hub_watch(int ai, char *out, size_t cap);
/* Test word "camlog": a line a frame of the main view on where the watched car falls in it (tools/camlog.py). */
void race_test_camlog(int on);
/* "steps=N" (a test): the cameras' real frame time is the frames' own N/60 s (0: measured). */
void race_test_camera_frame(float real);
/* Pause and Time Acceleration (spec_commandes 11.2, 11.3), read by the main loop (main.c) in the car and at the monitor,
   never under the menu of Escape. Pause: the session paused or going on (its sounds with it, "PAUSED" taken out at the
   end); race_pause_frame posts "PAUSED" again at every frame in the car while paused; race_paused_input takes a paused
   frame's camera commands and looks (no step runs). Time Acceleration: the game's time scale 1 <-> 30 ("*" on the
   monitor's session time). race_frame_scale: this frame's game time per real second: 0 paused, 1 in an instant replay
   (it plays on real time), the scale otherwise; a file played back sets the scale back to 1. */
void race_pause_command(void);
/* 0 where the game's Pause command does nothing: at the monitor in a race from the green to the end (sub_48F620). */
int race_pause_command_ok(void);
int race_paused(void);
void race_pause_frame(void);
/* Once a driving frame on the main thread, before its steps, paused or not, with the frame's real time: the game's
   cameras' manager for the commands it reads at every frame (spec_commandes 10: View Next / Previous / Original Vehicle,
   Push To change camera view, the swingman's adjustments, Toggle / Zero Free Move and the free view's Cam commands);
   the player file's seat and mirror keys the commands moved (written when the adjustment stops), Rearview as Toggle
   Mirror set it; the 11 aids; in an instant replay the camera commands as well; in the pause the car's commands of the
   game's world loop (Pit Request, Speed Limiter, bias, boost, Ignition, Starter, seat, Toggle AI Control...). */
void race_commands_frame(const RaceInput *in, float dt);
/* 1 for a command race_commands_frame takes at every frame (the aids, the camera manager's presses): the main loop keeps
   it for no later frame (main.c step_commands). */
int race_frame_command(int cmd);
/* At the monitor, once a frame (the session loaded, the player out of the car; port choice ~Monitor Pad Menus off): the
   game's commands that act there too (spec_commandes 1.4): the camera manager's (the five camera commands, View Next /
   Previous / Original Vehicle on the monitor's watched car, Push To change camera view, the swingman's adjustments, the
   free view and its Cam commands, the looks) and Toggle use of hardware plugins (sub_539CC0). Instant Replay is
   race_instant_replay. */
void race_monitor_commands(const RaceInput *in, float dt);
/* Display Vehicle Labels (spec_commandes 12.1; sub_4BA630): the labels of the view prepared last, at most cap (3): the
   cars present that the player does not drive, more than 3 m from the camera and within 175 m (400 m on the track's
   cameras), a car parked in its garage only when watched, each at its place plus its height + 0.25 m along its up axis,
   on the screen's w x h pixels and inside its margins, the nearest first (the car to follow first in a formation or
   behind the safety car); x, y the text's centre bottom, size 0.55 - 0.275 x distance / range, the driver's name ("Safety
   Car"). */
typedef struct RaceLabel {
    float x, y, size, dist;
    char text[64];
    int laggy; /* a remote car whose node lags (Display Laggy Labels, sub_4BA630) */
} RaceLabel;
/* only_laggy: the labels are off, Display Laggy Labels on: the laggy remote cars only (sub_4BA630). A remote car's label
   ends with its latency in ms, " [n]". */
int race_labels(RaceLabel *out, int cap, float w, float h, int only_laggy);
/* Show Seating (sub_51E260): the seats of the car the cameras show: its drivers, this machine's seat in it (-1 none), this
   machine's role on the network (3 driver, 2 passenger, 0 spectator; -1 off line). */
void race_seating(int *count, int *own, int *role);
/* Delay Vehicle Graphics (spec_multijoueur 2): the multiplayer's temporary vehicle, <VehiclesDir>MultiplayerVehicle.SCN,
   as a body (loaded once a track, 0 none); a remote car added now that this machine's player drives outside a race is
   shown with it until the player is back at the monitor or the next session begins (sub_480B90, sub_4BC7C0, sub_461680).
   race_net_delay_graphics: 1 when a car added now is to be so delayed. */
int race_net_temp_body(void);
int race_net_delay_graphics(void);
/* Port tool: the cameras' state for the test lines (watched car, free view, swingman). */
void race_camera_note(char *out, size_t cap);
void race_paused_input(const RaceInput *in);
void race_time_acc_command(void);
/* The keyboard's Ctrl+G (a fixed key of the PC game): the time scale 1 <-> 0.12. Ctrl+T is Time Acceleration's. */
void race_time_slow_command(void);
float race_time_acc(void);
float race_frame_scale(void);
/* Test word "simlog=N": the debug lines every N steps (0 off); race_simlog_take hands them to the main thread. */
void race_simlog(int every);
void race_simlog_take(void (*emit)(const char *line));
/* The session while the player sits at the monitor (or a file plays back): one frame of it, `steps` steps of 1/60 s
   (main.c: those of the game's clock, as in the car: real time times the time scale, 0 while paused); running: the
   session is not paused (a file in the studio moves by the frame's real time). */
void race_idle(int steps, int running);
/* The session's clock, s (test lines). */
double race_clock(void);
/* monitor=1 is the slow orbit shown in the monitor's replay window. */
/* Cockpit render targets (gauges, rear-view mirror); before anything is drawn to the screen this frame. */
void race_offscreen(void);
/* race_offscreen in two: what it reads (while the steps do not run), then what it draws (simthread.h). */
void race_offscreen_prepare(void);
void race_offscreen_execute(void);
void race_draw(float x, float y, float w, float h, int monitor);
/* race_draw in two, as race_offscreen. */
void race_draw_prepare(float x, float y, float w, float h, int monitor);
void race_draw_execute(void);
/* g7: the virtual mirrors of the frame prepared (spec_retros_cockpit 2), right after race_draw_execute or race_draw and
   before the HUD. */
void race_virtual_mirrors(void);
float race_speed_kph(void);
const char *race_camera_name(void);
/* 1 for the cockpit and nose views, where the game plays the inside sound set. */
int race_camera_inside(void);
/* Port tool (the "perf:" line): the camera of the frame, 0..RACE_VIEW_KINDS-1, and its name. */
#define RACE_VIEW_KINDS 7
int race_view_kind(void);
const char *race_view_kind_name(int kind);
/* Test word "simslow=N": each step of 1/60 s sleeps N microseconds on its thread. */
void race_test_slow(int us);

/* Sessions and timing. */
const char *race_session_name(void);
int race_session_is_race(void);
/* The monitor's session time as the game writes it (spec_menus_seance_options 2.7): "-:--:--" on a test day, "Paused",
   the time left h:mm:ss, a race's "m/N laps", "a/b mins", "p% complete"; "*" when the time scale is not 1. */
void race_session_clock(char *out, size_t cap);
/* 1 in a private qualifying (the monitor's name takes " (PRIVATE)"). */
int race_session_private(void);
int race_session_over(void);
/* Step 5, the dedicated server (spec_multijoueur 8.6): its pause at zero players; the session's end on its clock outside
   a race (0 none); the race's time since its green (0 before it). */
void race_server_pause(int on);
/* The dedicated program's frame, which draws nothing (its loop in main.c, between frames' steps): the hubs' changes of
   the steps into their history at once (what a joiner is given, protocol 20), the bodies' operations dropped (no body
   is drawn there). */
void race_dedicated_frame(void);
double race_session_end(void);
double race_since_green(void);
/* Next Session: a qualifying is first simulated to its end and gives the race grid; the session is closed (results
   written) and the next one begins. 0 when there is none. */
int race_next_session(void);
/* Finish Session: the rest of the session simulated (AI laps, retirements drawn), the session over; it stays. */
void race_finish_session(void);
/* Restart Race (the session closed, the race again) and Restart Weekend (the first session again). */
void race_restart_race(void);
void race_restart_weekend(void);
/* The monitor's buttons as the game shows them, without the game mode's rule (apps.c): RACE (the player can still drive),
   FINISH SESSION, NEXT SESSION; 1 on a test day. */
int race_can_drive(void);
int race_can_finish(void);
int race_can_next(void);
int race_test_day(void);
/* Add AI: a car more in its pit's garage (its index, -1 none). Boot: the AI car leaves the session. */
int race_add_ai(void);
/* Add AI is offered: outside the race, fewer cars than the field holds. */
int race_can_add_ai(void);
void race_boot(int ai);
/* Escape in the car (spec_menus_seance_options 2.9): with Exit Confirmation the menu opens (1, the session paused while
   it is open), else the car is left at once (0). race_exit_menu gives its lines ("Exit To Monitor", "Restart Race",
   "Instant Replay", "Cancel": those offered) and the line picked, 0 when closed; race_exit_key moves and picks. */
int race_exit_request(void);
/* No AI Control 0 (spec_controle_ia 2.6): after the player's finish, the black bars (0 open .. 1 closed) and, 5 s later,
   the way back to the monitor (1 once: leave the car as Exit To Monitor does). */
float race_letterbox(void);
/* The TV channel's module 0 on show (a cinematic script's walk along the grid): its background 2, a band of 50 % black
   over the lower two thirds of the picture (sub_517930, spec_mods_seuls 7). */
int race_tv_band(void);
/* The kiosk ([AUTOLAUNCH] QuickRace, spec_petits_systemes 9): race_set_no_player before race_load makes a session
   without the local player's car (the game's byte_73476D = 0: the field alone in the order, the results and the
   pictures, nothing to drive, the cameras on the field's cars), kept until set back. race_kiosk_begin at the
   session's first frame (the TV channel's module 1, the black bars closing over 3 s), race_kiosk_end at the way back
   (the bars opening in 0.1 s); race_monitor_letterbox: those bars over the monitor's picture, 0 open .. 1 closed. */
/* A line typed in the chat's box (sub_4C3BB0, spec_petits_systemes 2): sent ("<name>: <text>" to the message centre,
   the results, the replay and the cars the AI drives) only while the AI learns; 1 when sent. */
int race_chat_typed(const char *text);
/* The multiplayer (net.c): a car's state as the replay's recorder samples it (car 0 the player's, 1 + i the AI car i)
   and its gear; a client's session clock moved by d s to the server's; a chat line or a system message shown (the chat
   boxes, the message centre with in_car). */
struct ReplayCar;
int race_net_car(int car, struct ReplayCar *c, int *gear);
/* The player's car's pit stop as its animated crew reads it (crew_view_fill), for the other machines (net.c, protocol 15):
   0 without a stop called (s->call -1). */
struct AiCrewStop;
int race_net_stop(struct AiCrewStop *s);
void race_clock_shift(double d);
/* A remote car's effect received (net.c, protocol 15), AI car ai: kind 0 its compact state (n 6 or 16 bytes), kept for
   its 40 Hz passes; 1 a backfire; 2 a wall skid (point, normal, amount); t on the session clock. Recorded in the
   replay as the car's own would be. */
void race_fx_remote(int ai, int kind, double t, const uint8_t *state, int n, const float wall[7]);
/* A remote car's damage received (net.c, protocol 20), AI car ai: its body's operations (drawn as on its own machine, with
   ~Deform AI Cars) or its hubs (its history: drawn as on its own machine); recorded in the replay as the car's own would
   be. race_net_hubs: the latest hubs of car (0 the player, 1 + i the AI car i), for a joiner; 0 none moved. */
struct NetDamage;
void race_damage_remote(int ai, const struct NetDamage *d);
int race_net_hubs(int car, struct NetDamage *d);
/* The multiplayer's part of race.c (spec_multijoueur 8, 12): race_net_mode 0 offline, 1 the server (its steward decides the
   session; its start runs on the session's clock, not on its player getting in), 2 a client (the server's race control,
   race_net_control_set, applied at each step: the start's phases and times, the caution, the local yellows; no incident,
   no caution cycle, no skip of its own; no simulated end of the qualifying). The sessions' serial (a restart is a new
   session) and how the current one began (0 the next, 1 the race again, 2 the weekend again). */
struct NetControl;
void race_net_mode(int mode);
unsigned race_session_serial(int *how);
/* A client's session numbered as the server's (step 5). */
void race_net_serial(unsigned serial);
void race_net_control_get(struct NetControl *c);
void race_net_control_set(const struct NetControl *c);
/* The weekend's sessions as made (kind, seconds, lap limit; the server's information) and a client's weekend made from the
   server's at its next race_load (n 0: its own again). */
int race_session_table(int *kind, float *seconds, int *laps, int cap);
void race_net_sessions(const int *kind, const float *seconds, const int *laps, int n);
/* The race's grid: a client's place (0-based) from the server's; the server's order as car ids (-1 the player, else the AI
   index) and its edit (Edit Grid, /editgrid), effective at the start's procedure. */
void race_net_grid_place(int place);
/* A client's own car's garage from the server (spec_multijoueur 8.10, net.c). */
void race_net_garage(int pit, int spot);
/* The server's weather on a client (spec_multijoueur 9.1): its session's setup (the seed, the Weather mode, the mode 4
   file's seed, the start in seconds after midnight, the scale, the clouds' maps) and its state (weather_pack's 14
   bytes); and the server's own setup for its clients. */
void race_net_weather(unsigned seed, int mode, unsigned m4_seed, double start, float scale, const char *cloud_s, const char *cloud_r);
void race_net_weather_state(const unsigned char state[14]);
void race_net_weather_setup(unsigned *seed, int *mode, double *start, float *scale);
int race_grid_order(int *id, int cap);
void race_grid_set(const int *id, int n);
/* The player's car's finish status (0 running, 1 finished, 2 retired, 3 disqualified), its retirement's reason and its
   race time at the flag. */
int race_player_status(int *why, float *finish_t);
/* The server's administrator on the player's car: a penalty given (add 1: type 0 stop/go of secs, 1 drive-through, 2
   longest line) or taken off (add 0, type 3 every one); laps added or taken (-10..10). */
void race_net_penalty(int add, int type, int secs);
void race_net_laps(int delta);
/* The session of that kind begun from its start (a client following the server's change of session or restart; the
   server's /restartwarmup): 0 when the weekend has none. */
int race_goto_session(int kind);
/* The server's standings on a client: the cars' ids in its order (-1 the player, else the AI index); n 0: its own order. */
void race_net_order(const int *id, int n);
/* The server's administrator (spec_multijoueur 4.3): /throwyellow (laps over 1 its length; Flag Rules 2, a race under
   way; 1 done) and /clearyellow (laps -1); /racelength's laps and minutes for the weekend's race (0 none). */
int race_net_throw_yellow(int laps);
/* The race's start procedure has begun (its cars placed on the grid). */
int race_start_begun(void);
void race_net_race_length(int laps, float minutes);
float race_net_race_minutes(void);
void race_chat_show(const char *line, int in_car);
void race_set_no_player(int on);
int race_no_player(void);
void race_kiosk_begin(void);
void race_kiosk_end(void);
float race_monitor_letterbox(void);
/* No AI Control 0 with the kiosk's session (sub_4BCF20 -> sub_4BCE50): 1 when the field's first car has finished or
   is disqualified and the TV channel is empty, the game's way back to the main menu. */
int race_kiosk_field_done(void);
/* Port tool, log.txt: phase 2's frames and their time, the hostesses' placing (PORTING "Pre-race presentation…"). */
void race_cinema_prof_line(char *out, size_t cap, int frames);
int race_auto_monitor(void);
int race_exit_menu(const char **labels, int cap, int *sel);
void race_exit_key(int up, int down, int ok, int cancel);
/* The line picked in that menu becomes line (the game's mouse over it), when it is one of its lines. */
void race_exit_select(int line);
/* The last results file written ("" none). */
const char *race_results_file(void);
/* Test log: what last started the race again ("" never). */
const char *race_restart_note(void);
int race_lap(void);
float race_lap_time(void);   /* running lap, s; negative before the first timed lap */
float race_last_lap(void);   /* 0 if none */
float race_best_lap(void);
/* Monitor grid, leader first. gap is seconds behind the leader (finish times once both have the flag); laps_down
   is the leader's laps less this car's. */
typedef struct RaceStanding {
    char name[48];
    char team[32];
    char cls[16];
    int laps;
    float best;
    float gap;
    int laps_down;
    int player;
    int ai; /* -1 is the player, otherwise the AI index */
    int status; /* race finish status: 0 running, 1 took the flag, 2 retired (DNF), 3 disqualified (DQ) */
    float finish_t; /* race time at the flag, s (0 before) */
    int dnf_why;    /* retirement reason (spec_commissaire 2.1): 0 none, 1 engine, 6 accident, 9 fuel */
} RaceStanding;
/* Laps of the race with those the cautions added, 0 for a timed race or outside a race. */
int race_laps_total(void);
/* The session's lap limit (the race's laps, a session's <Session>Laps), 0 none. */
int race_lap_limit(void);
/* 1 once the race has its green (gaps are shown from then on). */
int race_green(void);
int race_standings(RaceStanding *out, int cap);
/* The rows race_standings can give in this session: the player and every AI car of the field (a caller's table is
   sized by it; spec_nombre_adversaires). */
int race_field_n(void);
/* Monitor: watch this row of race_standings. The picture is that car's cockpit. */
void race_watch_row(int row);
int race_watched_ai(void);
/* The car the cameras follow, the one the HUD and the instruments show (dword_756A64): -1 the player's. */
int race_follow_ai(void);
/* The HUD's gap from car a (ahead) to car b (sub_4B8A60; ai -1 the player): seconds on the same lap (reference times, or
   with Realtime Splits off the crossings of the timing point b last crossed), else whole laps. 0: no gap. */
int race_hud_gap(int a, int b, float *secs, int *laps);
/* The player's lap distance cut on the line (m). */
float race_player_lap_dist(void);
/* The Automap's lane offset of a car (ai -1 the player's): -1 up, +1 down (0.005 of the zone's height), 0 none. */
int race_map_lane(int ai);
int race_place(void);
float race_sector(int index); /* last sector 1/2 split of this lap, 0 if not crossed */
int race_in_pits(void);
int race_limiter(void);
float race_pit_limit_kph(void);
/* The lane's limit Vp in m/s as the game keeps it (flt_9D4B6C: game_kph_ms of race_pit_limit_kph). */
float race_pit_vp(void);
int race_headlights(void);
/* The headlights the player's car shows (spec_phares 2, 4): its switch, or lit by the steward while the game drives it. */
int race_headlights_shown(void);
/* The last message, 4 s (the HUD's message centre shows them all, see hud.h). */
const char *race_message(void);
/* Start lights: 0 hidden, 1 red countdown (lit of count), 2 green. */
int race_start_lights(int *count, int *lit);
/* The pit menu of the MFD's pit page (spec_hud 8, sub_55DA90 / sub_55F620): every visible line in the game's order,
   label and value as the game writes them; selectable is 0 for a line with a single option. */
typedef struct RacePitLine {
    char label[24];
    char value[48];
    int selectable;
} RacePitLine;
int race_pit_lines(RacePitLine *out, int cap, int *selected);
/* Pit Menu Up / Down / Inc / Dec while the pit page is shown (sub_4B7430, sub_55F570 / sub_55F5D0). */
void race_pit_key(int up, int down, int inc, int dec);
const char *race_penalty(void);
/* What the HUD shows of the player's car and session (spec_hud 5 to 7). */
typedef struct RaceHud {
    int session;          /* the exe's numbering: 0 test day, 1-4 practice, 5 qualifying, 6 warm-up, 7 race */
    int green;            /* the session has gone green */
    int laps;             /* laps completed */
    int laps_total;       /* race laps with the ones the cautions added, 0 without a lap limit */
    int sector;           /* 0, 1, 2: the sector the car is in */
    int timed;            /* the lap in progress is timed */
    float lap_time;       /* running lap, s */
    float since_line;     /* s since the last line crossing, 1e9 before one */
    float last_lap;
    float split_now[3];   /* last crossing of each timing point: [0] the line (lap time), [1] sector 1, [2] sector 2
                             (cumulative from the line), 0 if not crossed */
    float best_split[3];  /* the same points on the car's best lap */
    float prev_best;      /* the best lap before the last one beat it, 0 if none */
    float tod;            /* time of day, s after midnight, < 0 unknown */
    float time_shown;     /* page 6 time, s, < 0 for none */
    int time_kind;        /* 0 TEST TIME, 1 TIME LEFT, 2 RACE TIME */
    int pit_state;        /* 0 none, 1 requested, 2 in the pit lane, 3 being serviced, 4 stop done */
    int penalty;          /* the one to serve: 0 none, 1 drive-through, 2 stop/go */
    int finish_status;    /* RaceStanding.status of the player */
    int pits_closed;      /* closed to the player now (caution states 1, 2, 3 off the lead lap) */
    int queued;           /* in the caution queue behind the safety car */
    int next_pit_lap;     /* next planned stop of the setup's strategy, 0 for none */
    float fuel_k;         /* laps per litre estimate of the setup, 0 unknown */
    float lap_dist;       /* metres along the lap */
    int in_pits;
    int dent[8];          /* dent severity 0..2 of the eight places round the body (sub_58FB40): 0 front, 1 front left,
                             2 left, 3 rear left, 4 rear, 5 rear right, 6 right, 7 front right */
    int wing_gone[2];     /* front, rear wing knocked off */
    /* What the HUD reads of the watched car besides (spec_hud 5, 7.8, 9, 11): */
    int watched_ai;       /* -1 the player's car, else that AI car */
    int control;          /* its control type (sub_51E260): 0 the player, 1 the AI (the player's car under Toggle AI
                             Control too) */
    int ignition;         /* the player's ignition switch */
    float rpm, speed;     /* rpm, m/s */
    int gear;             /* -1 reverse, 0 neutral */
    float up_rpm;         /* its upshift point: the gear turns red above it (sub_51C120) */
    float full_rpm;       /* the tachometer's full scale: the rev limit of the factory setting (sub_5A1630), 0 none */
    float fuel_frac;      /* its fuel over its tank */
    int overheat;         /* the player's engine overheats (sub_4B8CC0: oil above H0 + 3 H1 with failures on, the watched
                             car the player's) */
    int fuel_low;         /* fuel under 0.05 x Fuel Consumption Multiplier of the tank (sub_4B8D30) */
    int yellow_lit;       /* the yellow icon and LEDFY now (sub_4B60D0: a local yellow where it is; under a caution its
                             first half of each second, or lit in the queue with the caution pending or the safety car out) */
    int engine_state;     /* the damage picture's engine (sub_4B7170, part 11): 0, 1 overheating, 2 broken and smoking,
                             3 broken without smoke (blinks) */
    int follow;           /* the Automap's car to follow (sub_4822F0): AI index, -2 the safety car, -1 none */
} RaceHud;
void race_hud(RaceHud *out);
/* The same for the watched car: ai -1 the player (race_hud), else that AI car's laps, sector, lap times and splits
   (the cockpit's LCD, spec_lcd_tableau 4.1). */
void race_hud_car(int ai, RaceHud *out);
/* The splits of a car's best lap ([0] the lap, [1] sector 1, [2] sector 2): ai -1 the player. */
void race_best_splits(int ai, float out[3]);
/* Camera of the driving view: 0 cockpit, 1 nosecam, 2 TV cockpit, 3 onboard, 4 swingman, 5 trackside. */
int race_camera_kind(void);
/* Flags shown to the player (RACE_FLAG_* bits): the full-course caution with its state in text, a local yellow
   ahead, the blue flag, the green of a restart. */
enum { RACE_FLAG_CAUTION = 1, RACE_FLAG_YELLOW = 2, RACE_FLAG_BLUE = 4, RACE_FLAG_GREEN = 8 };
int race_flags(char *text, size_t cap);
/* Emulator test only: -1 normal, 0 no full-course caution, 1 one forced 120 s after the green, 2 the steward's. */
void race_test_yellow(int mode);
/* Test word "ruletest": from 5 s after a race's green, one step a second, the steward's rules on the player's car
   (penalties given, crossings, a cut by two teleports, the flag with penalties owed), each step's state in log.txt. */
void race_test_rules(int on);
/* Test word "sesmins=N": every session of the weekend but the race lasts N minutes (0: the rules' durations). */
void race_test_session_minutes(float minutes);
/* Emulator test only ("weather=N"): the Weather option of the test's sessions (0..5), -1 the player file's. */
void race_test_weather(int mode);
/* Test word "wseed=N" (port tool): every session's weather seed N (weather.h WeatherSetup.seed); 0 a new one drawn at
   each session (the default). */
void race_test_weather_seed(unsigned seed);
/* Test word "wcond=C" (port tool, pictures of a rain's strength): the conditions of the weathers 0..3 set to C (0..1;
   the rain is (C - 0.70) / 0.30 by the game's law); 0 the mode's. */
void race_test_weather_cond(float cond);
/* Test word "look=P,H" (port tool, the sky's pictures): every view raised by P degrees and turned by H. */
void race_test_look(float pitch, float heading);
/* Test word "viewat=EX,EY,EZ,TX,TY,TZ" (port tool, pictures): the view's eye and target held in the watched car's space. */
void race_test_view(const float v[6]);
/* Test word "viewworld=EX,EY,EZ,TX,TY,TZ" (port tool): the view's eye and target in the world, held. */
void race_test_view_world(const float v[6]);
/* The wiper tool (wipertool.c): "viewat=" let go (the camera's own view again), and the ray of the main view's pixel
   (px, py) (pixels of the surface) in the watched car's space: its origin the eye, its direction unit; 0 without a view. */
void race_test_view_off(void);
/* The player's race model loaded again for the wiper tool (spin_wipers_reload), between two batches of steps. */
int race_wiper_reload(void);
int race_view_ray(float px, float py, float o[3], float d[3]);
/* Test word "campath=FILE" (port tool, the trailer's moving cameras): the keys of FILE (race.c); returns their count. */
int race_test_campath(const char *path);
/* Test word "carsolo" (port tool, the site's pictures of a car): the main view draws the cars alone, over black and
   white in turn (track_test_car_solo), the watched car's meshes at their near detail and the near plane just in front
   of it whatever the camera's distance (a long lens from far away, campath), the AI cars left out. */
void race_test_car_solo(int on);
/* Test word "wsteps=C0,T:C,..." (port tool, the trailer's weather): every session's weather a block of steps (race.c). */
void race_test_weather_steps(const char *text);
/* Test word "drymap=T1,T2,..." (port tool, ~Dry Line): the surface's picture from above at those times of the session's
   clock (track.h track_surface_picture). */
void race_test_drymap_times(const char *text);
/* Test word "drylog" (port tool, ~Dry Line): the journal's "dryline:" line every 10 s of the session (a pass over every
   cell of the surface). */
void race_test_drylog(int on);
/* Test words "watchcar=N" (the cameras follow AI car N) and "carlog" (every quarter of a second each car's speed and
   place, and the pieces knocked off; race_test_carlog_frame once a frame): port tools, the trailer's pictures. */
void race_test_watch(int ai);
/* Test word "softrerun" (main.c, PORTING "Soft pieces in the replays and at the monitor (port choice)"): the replays run
   the soft pieces again instead of drawing their records (the way before 25 November 2026). */
void race_test_soft_rerun(int on);
/* Port tool ("carsurvey", apps.c apps_car_survey): a vehicle's cameras as its load reads them (its Cameras= and Cockpit=
   files found, the cameras parsed, the eye point, the mirror's keys), one line. The length written. */
size_t race_survey_cams(const char *veh_path, char *out, size_t cap);
/* The driver's eye at rest in the car's frame, as the cockpit camera places it (spec_cameras 4.1, 4.2: the cockpit
   info's Eyepoint plus the vehicle's COCKPIT camera's PositionOffset; no seat setting, no head movement, no vibration),
   the vehicle's cameras and cockpit info read as its load reads them (ai: an AI car's upgrade levels). 1 when the vehicle
   gives one or the other; 0 (out untouched) when it gives neither. The port's rain on the cars (spin.c
   rain_roof_over_cockpit: a roof over the driver). */
int race_vehicle_eye(const char *veh_path, int ai, float out[3]);
void race_test_carlog(int on);
void race_test_carlog_frame(void);
/* Emulator test only ("pittest"): the player's car, its stop requested, low on fuel and with worn tyres, is put on its
   pit box as if it had come down the lane (lane entry messages included); the crew then serves it. The log gets the
   stop every second (race_test_pit_line). */
void race_test_pitstop(float fuel, const float wear[4]);
/* Test word "pitdrive" (main.c): the stop asked, the car put in the lane back metres before its stall's mark and side
   metres to the stall's right, standing; race_test_pit_probe: what the service's start reads (pit_update). */
typedef struct RacePitProbe {
    float along, across, side, dist3, dot, turn, speed, front_z, outline_len; /* R against the mark (m), the outline's length */
    int state, arrived, in_pits;
} RacePitProbe;
void race_test_pit_place(float back, float side);
/* Test word "limitdrive" (main.c): the player's car put standing on grid slot `slot` (its pose, the engine running at
   once), whatever the session. */
void race_test_grid_put(int slot);
/* Test word "putwp" (main.c): the player's car put standing at pos with the heading yaw (its point R there), whatever
   the session. */
void race_test_put(const float pos[3], float yaw);
/* Test word "mppitswap=T" (port tool, main.c): the pit menu's DRIVER line set to the car's driver n (its option). */
void race_test_pit_driver(int n);
int race_test_pit_probe(RacePitProbe *p);
/* Test word "lanefollow" (main.c): the player's car put standing in the pits, at its garage's spot (lane 0) or at pos
   with the heading yaw on the lane, its stop asked (lane 1: past the XPITIN line, in the pits; 2: on the pit branch
   before it, out of the pits until it crosses the line). */
void race_test_lane_put(const float pos[3], float yaw, int lane);
/* Test word "pitcall" (with "pittest"): the stop asked before the car is put on its box (the crew comes out first);
   stopgo ("pitstopgo"): a stop/go penalty given first, the stop serves it alone. */
void race_test_pit_request(int stopgo);
int race_test_pit_line(char *out, size_t cap);
/* Test word "tyrelist": the pit menu's tyre options of the player's car ("No Change", then the compounds listed). */
int race_test_pit_tyres(char *out, size_t cap);
/* One line of the caution and the safety car for the emulator test log. */
int race_flag_debug(char *out, size_t cap);

/* Replay (spec_replay.md; recorder and player in replay.c). Each session records when Record Replays or Record Hotlaps
   is 1 (slot 0 our car, 1 + i AI car i) and is saved at its end (race, or Save All Replay Sessions).
   race_instant_replay: the Instant Replay command while driving: the session pauses and the last Instant Replay
   Length seconds play; a second call ends it (the bars open, then the session goes on). 0 when nothing is recorded. */
int race_instant_replay(void);
void race_instant_replay_stop(void);
int race_instant_active(void);
/* At the monitor during an instant replay (Auto Monitor Replay): its delay behind the session, s (sub_4C96A0); 0 live. */
int race_tape_delay(void);
/* A .Vcr played back: set before race_load (no recording, the session stays frozen), then the slots of the file for
   our car and the AI cars loaded in its order. */
void race_replay_mode(int on);
int race_replay_mode_on(void);
void race_replay_map(int player_slot, const int *ai_slots, int n);
/* REPLAYCHANGEVEHICLE: the next car for the camera. */
void race_watch_next(void);
/* In a file's studio, then: the active camera becomes the current clip's (sub_44B5F0). */
void race_studio_camera_to_clip(void);
/* The active camera as the studio keeps it (studio.h: group, name, watched car's slot). */
struct StudioCamera;
void race_studio_camera_now(struct StudioCamera *out);
/* The clips' pictures on the timeline (spec_replay 9.9): race_studio_thumb asks for clip i's, its box w x h on the screen,
   and gives its texture once made (0 before); race_studio_thumbs_exec, once per frame before the views, makes those
   asked for and frees those no longer asked for. */
unsigned race_studio_thumb(int clip, int w, int h);
void race_studio_thumbs_exec(void);
/* The followed car at the replay time: driver, speed (m/s), rpm, gear. 0 outside a replay. */
int race_replay_car(char *driver, size_t cap, float *speed, float *rpm, int *gear);
/* The followed car's slot in the replay (its timing texts, its place), -1 none. */
int race_replay_slot(void);

/* Force feedback (ffb.c, spec_pc_entrees 5.4): the car the views follow. own: the local player's car in the player's
   hands (the game's "no driving" flag N is its opposite: another car watched, a replay played, an instant replay,
   Autopit driving it in the pit lane); parked: own, but not driven (the monitor: the car in its garage); paused: the
   session's pause, its menu of Escape or an instant replay. For another car: its steering command (Mimic Steering),
   brake, engine (rad/s), wheels' spin when known (0 otherwise), rpm and its limit. session: a session is loaded. */
typedef struct RaceFfbWatch {
    int session, own, parked, paused;
    /* Toggle use of hardware plugins (spec_commandes 15): on, a force feedback plugin plays (the port's Real Feel) */
    int hw_plugins;
    float steer, brake, engine, rpm, rpm_max;
    float wheel[4];
    /* wheels: an AI car watched gave its wheels (ai_ffb_wheels): the front ones' contact and the ground under each */
    int wheels, contact[2], surface[4];
} RaceFfbWatch;
void race_ffb_watch(RaceFfbWatch *out);
