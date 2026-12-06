/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "menu.h"

/* Game sound on top of audio.c, driven by rFactor's own files: UI.OSC gizmo sounds (UIData\UISounds), the Music
   folder, the vehicle .sfx, GameData\Sounds\Ambient|Secondary|Default and the commentary/spotter script.
   Volumes follow the player file's [ Sound Options ] through settings_value(). */

enum { SOUND_UI_CLICK = GIZMO_SOUND_CLICK, SOUND_UI_FOCUS = GIZMO_SOUND_FOCUS, SOUND_UI_RELEASE = GIZMO_SOUND_RELEASE };
enum { SOUND_SURF_DRY, SOUND_SURF_WET, SOUND_SURF_GRASS, SOUND_SURF_DIRT, SOUND_SURF_GRAVEL, SOUND_SURF_RUMBLE };
enum { SOUND_HIT_WALL, SOUND_HIT_CAR, SOUND_HIT_CONE, SOUND_HIT_TIREWALL };
/* OFF: car silent. DRIVING: normal. MONITOR: outside sounds only if "Realtime In Monitor" is on, plus the pit
   ambience at "Pit Volume". */
enum { SOUND_CAR_OFF, SOUND_CAR_DRIVING, SOUND_CAR_MONITOR };
enum {
    SOUND_EV_LIGHT_RED, SOUND_EV_LIGHT_GREEN, SOUND_EV_RACE_START, SOUND_EV_WHEELGUN, SOUND_EV_SCREENSHOT,
    SOUND_EV_LIMITER, SOUND_EV_LAUNCH, SOUND_EV_SEAT, SOUND_EV_MIRROR,
};

typedef struct SoundCarState {
    int car;                       /* the vehicle: 0 the player's car, 1 + i the AI car i */
    float pos[3], rot[9], vel[3];  /* its place, axes (rows: left, up, rear) and velocity in the world */
    float rpm, idle_rpm, max_rpm;  /* max_rpm: rev limit */
    float throttle;                /* 0..1 as applied to the engine */
    float brake;                   /* 0..1 pedal */
    float speed;                   /* m/s */
    int gear;                      /* -1 reverse, 0 neutral, 1.. (after any shift this frame) */
    int shifted_up, shifted_down;  /* 1 on the frame a gear change happens */
    int starting;                  /* 1 on the frame the engine catches under the starter (the sound 53, spec_son 4.5) */
    float drive_rpm;               /* gearbox output shaft: |mean spin of the driven wheels (rear, front or all four)
                                      x final drive| in rpm (rad/s x 30/pi). Drives the gear whine; 0 = no whine */
    float drive_torque;            /* Nm through the gearbox output shaft, negative on overrun (AI cars: engine torque,
                                      0 in neutral); 0 estimates from throttle */
    float slip_lat[4];             /* LF RF LR RR: sine of the slip angle */
    float slip_long[4];            /* slip ratio (wheel surface speed - ground speed) / ground speed */
    float load[4];                 /* tyre load, N (0 = wheel in the air) */
    int surface[4];                /* SOUND_SURF_* under each wheel */
    float impact;                  /* closing speed (m/s) on the frame of a collision, else 0 */
    int impact_kind;               /* SOUND_HIT_* */
    float scrape;                  /* body scraping (sound 39): volume 0..1, 0 none (phys_scrape_sound) */
    float scrape_pitch, scrape_pt[3];
    int inside;                    /* camera on this car in Cockpit, TV Cockpit, Nose or an Onboard (LocalCam) view */
    float cam_distance;            /* camera to car, m (0 inside) */
    float cam_closing;             /* m/s, positive when camera and car approach (Doppler); only used while
                                      sound_car_camera() is not being called */
    float pan;                     /* -1 left .. 1 right: dot of the camera's right axis with the direction to the car */
    int horn, traction_control, on_fire;
    float tc;                      /* the traction control's cut 0..1 (the sound 58 at min(1, 4 x it)) */
    int non_player;                /* not read: the driver's ratio and engine mix are the vehicle's, fixed at its load */
    int starter;                   /* 1 while the starter cranks (the loop 52, ENGINE_STARTING) */
    float speed_frac;              /* the driven wheels' speed over the car's top speed (rev limit in the top gear), 0..1:
                                      the gear changes' pitch (spec_son 4.3) */
    float wheel_spin[4];           /* wheel spins, rad/s (the brakes' hiss) */
    float air[3];                  /* the air around the car in the world, m/s: the mean of its two wake samples (the
                                      drafting, spec_aero_joueur 10.4), 0 out of any wake; the wind blows at |air - vel| */
    float wheel_pt[4][3];          /* the wheels' centres in the car's axes (where the tyre sounds come from) */
    float impact_pt[3];            /* the hit's point in the car's axes, when impact_pt_set */
    int impact_pt_set;
    int replayed;                  /* a replayed car (the game's types 2 and 3): its tyres from rp_contact and rp_skid
                                      (spec_son 3.5), its brakes at 0.75 while it brakes */
    float rp_contact[4];           /* 10 x (ground + radius + 0.05 - wheel height): 1 on the ground, 0 from 10 cm up */
    float rp_skid[4];              /* the hard-skid intensity of the recorded state, 0..1 */
    int backfire;                  /* the backfire event of this frame: VS_BACKFIRE_1..3 (1..3), 0 none (spec_effets 7) */
    float fire;                    /* the flames' intensity: VS_ON_FIRE at this volume (spec_effets 6.4) */
    /* The tyre sounds of the car watched (spec_son 3): what the game's vehicle holds per wheel at its 40 Hz tick.
       have_grip: grip[], fmax[], slide_speed[], roll_id[] and skid_id[] are filled (else an estimate from slip_lat /
       slip_long and the load, for a replayed car). */
    int have_grip;
    float grip[4];                 /* g, the tyre's grip fraction: 1 while it holds, falls past the peak, 0 in the air */
    float fmax[4];                 /* Fmax, the tyre's peak force, N (0 in the air): what the volumes are scaled by */
    float slide_speed[4];          /* |v_c|, the contact's sliding speed over the ground, m/s */
    int roll_id[4], skid_id[4];    /* the vehicle sounds of the TDF block under the wheel (17..23, 34..38, 40, 45); 0 none */
    int full_physics;              /* the car runs the player's physics (the game's vehicle type 0): skids from g 0.83
                                      and the scrub; any other car skids from g 0.5 and never scrubs */
    float wheel_speed[4];          /* wheel spin x radius, m/s (brake hiss); all 0 = speed x (1 + slip_long) */
    float impact_impulse;          /* N s of the collision; 0 = 1000 kg x impact */
    int downshifting;              /* 1 while a downshift is in progress (not read: the backfire is an event) */
} SoundCarState;


/* Another car of the field (spec_son 0), every step: what its engine, its gearbox and its events sound from. */
typedef struct SoundOther {
    int present;                   /* on the track (out of its garage) */
    float pos[3], vel[3];
    float rpm, idle_rpm, max_rpm, throttle;
    int gear;
    float shaft_rpm, torque;       /* the gearbox's output speed (rpm) and the engine's torque (Nm, 0 in neutral) */
    float speed_frac;              /* as SoundCarState's */
    int backfire;                  /* VS_BACKFIRE_1..3 (1..3) of the step, 0 none */
    float fire;
    int horn;
    int silent_shifts;             /* no gear change sounds (the game's accelerated replay) */
    int replayed;                  /* a replayed car: its tyres as SoundCarState's */
    int roll_id[4], skid_id[4];
    float rp_contact[4], rp_skid[4];
    /* A hit of its collision passes (spec_contact 16.10): its size (N s, 0 none), SOUND_HIT_* and its point in the car's
       axes. */
    float impact_impulse;
    int impact_kind;
    float impact_pt[3];
    /* The body scraping of its last collision pass (sound 39, spec_son 13.2): volume 0..1 (0 none), pitch, point in the
       car's axes. */
    float scrape, scrape_pitch, scrape_pt[3];
} SoundOther;

/* After settings_load(): opens audio, reads Config.ini folders, preloads UISounds, lists Music, loads commentary. */
/* Another rFm: SoundDir and MusicDir read again (its ConfigOverrides), the music listed again. */
void sound_config_changed(void);
/* The series' archive changed what some sound files are (modfs.h modfs_select; in the menus, no car loaded): the cars'
   banks and samples kept are dropped (read again at the next load) and the menus' sounds read again. */
void sound_files_changed(void);
/* Port choice ~Series Refresh (apps.c series_refresh): the menus' sounds read again from the new series' OptionsSounds
   (its ConfigOverrides, else Config.ini), as a start on it reads them, the cars' sounds dropped (sound_files_changed);
   out gets a line for the log. */
void sound_series_refresh(char *out, size_t cap);
/* Port tools ("carsurvey", apps.c apps_car_survey; "soundsurvey", apps_sound_survey): a vehicle's bank as its load reads
   it (bank_read: default.sfx, then the car's .sfx found from the VEH's folder and its upgrade levels' SFX= lines; ai:
   an AI car's levels), told to fn item by item without loading a sample: kind SOUND_SURVEY_BANK the .sfx (where its
   path, 0 not found; name the VEH's Sounds= value), SOUND_SURVEY_DEFAULTS the default.sfx read (where, 0 none),
   SOUND_SURVEY_UPGRADES the SFX= lines of its upgrade levels (name their count, why their types and levels),
   SOUND_SURVEY_LONG a value of the car's .sfx longer than the port keeps (name the key, why the value), then each sound
   of each view that names a sample (slot "in engine power 1"...; name with ".wav" added as the game opens it; gain;
   origin the step of the reading that named it, "default.sfx", "sfx", "upgrade"): SOUND_SURVEY_GAME found the game's
   way (the name from the game's folder, then from VehicleSound, then from SoundDir), SOUND_SURVEY_PORT found only the
   port's way (the .sfx's own folder, the VEH's folders), SOUND_SURVEY_MISSING none; why: 0 when audio_probe takes the
   file, else why it is refused. Before sound_init too (the folders read from Config.ini and the series'
   ConfigOverrides; default.sfx as a run started in that series reads it). */
enum {
    SOUND_SURVEY_BANK,
    SOUND_SURVEY_LONG,
    SOUND_SURVEY_GAME,
    SOUND_SURVEY_PORT,
    SOUND_SURVEY_MISSING,
    SOUND_SURVEY_DEFAULTS,
    SOUND_SURVEY_UPGRADES
};
typedef struct SoundSurveyItem {
    int kind;
    const char *slot, *name, *where, *why, *origin;
    float gain;
} SoundSurveyItem;
typedef void (*SoundSurveyNote)(void *ctx, const SoundSurveyItem *item);
void sound_survey(const char *root, const char *veh_path, int ai, SoundSurveyNote fn, void *ctx);
int sound_init(const char *root);
void sound_shutdown(void);
/* Every frame (menus and race): volumes from the settings, music playlist, commentary queue. */
void sound_update(float dt);

void sound_ui(const Gizmo *g, int event);
/* Plays the focus sound when the gizmo under the cursor changes; pass 0 when nothing is hovered. */
void sound_ui_hover(const Gizmo *g);
/* Shuffled loop over the Music folder while on and the player's "Music" toggle allows it. */
void sound_menu_music(int on);
/* The next start of the music comes in from silence over secs (the kiosk's session, spec_petits_systemes 9). */
void sound_music_fade_in(float secs);

/* The player's car (vehicle 0): every vehicle of the session before is forgotten, the voices' pool takes "Maximum
   Effects" places. */
int sound_car_load(const char *veh_path);
void sound_car_unload(void);
/* Another car's sounds (vehicle 1 + i): read once per .veh; sound_other_loaded tells whether car already has them. */
int sound_other_load(int car, const char *veh_path);
int sound_other_loaded(int car, const char *veh_path);
void sound_other(int car, const SoundOther *o);
/* Once per step of the field, after sound_car_update and every sound_other: the vehicles' sounds, the ambience and the
   voices (spec_son 2.2). */
void sound_field_frame(float dt);
/* The listener (spec_son 2.4), once per drawn frame: the camera's eye and what it looks at; inside: it rides in a car. */
void sound_listener(const float eye[3], const float target[3], int inside);
/* What the camera manager gives the listener after it (sub_43C7B0, spec_son 13.6), once per drawn frame: pos, the
   trackside camera's ListenerPos (0: the eye); vel, the watched car's velocity for the cameras of the vehicle (0: the
   camera's own moves); vol, the camera's ListenerVol (1 without), a factor of every voice's gain. */
void sound_listener_cam(const float pos[3], const float vel[3], float vol);
/* The AI car watched on the monitor: its own sounds when its .sfx differs from the player's; 0 = the player's. */
void sound_car_watch(const char *veh_path);
void sound_car_mode(int mode);
void sound_car_update(const SoundCarState *s, float dt);
/* Once per drawn frame, with the camera and car poses of that frame: camera-to-car distance, m (0 or less when the
   camera rides in the car). The Doppler shift comes from these samples timed on the dt of sound_car_update. */
void sound_car_camera(float distance);
/* Back to the monitor (sub_54A620): every voice and stream stopped at once; what the vehicles still ask sounds again. */
void sound_stop_all(void);
/* Freezes car and effect voices (pause menu) without losing their state. */
void sound_pause_car(int paused);

/* The track TDF's own collision sounds (InsideColl / OutsideColl, the vehicle sound 51), for the hits on the blocks
   that name them; "" none (the game has no other file for it). */
void sound_tdf_coll(const char *inside, const char *outside);
/* The same for the TDF's own rolling sound (InsideRoad / OutsideRoad, the vehicle sound 23). */
void sound_tdf_road(const char *inside, const char *outside);
/* Crowd loop and start/pit one-shots; distance is camera to the nearest grandstand, m. */
void sound_track_load(const char *gdb_path);
void sound_track_unload(void);
void sound_crowd(float distance);
void sound_event(int event);
/* 1 when the event's sound is loaded (the screenshot's: with the session's sounds). */
int sound_event_ready(int event);
/* The scene's sounding objects (spec_son 7), after sound_track_load: the SCN's Special2 type (1 crowd, 2 air horns,
   6 public address, 7 pit horn) and the centre of the object's first mesh; the start lights' place (their sounds
   come from it). */
/* The emitter type of the scene's HELICOPTER instance (not a Special2 number). */
#define SOUND_HELICOPTER 200
void sound_emitter(int type, const float pos[3]);
void sound_lights_at(const float pos[3]);
/* The session's phase for the crowd (spec_son 7): 1, 2 grid; 3 formation; 4 the lights (value: seconds to the green);
   5 running (value: the qualifying's elapsed share, or the race's laps done over its laps - 1); 8 over (value: seconds
   since); 0 none. */
void sound_race_phase(int phase, float value);

/* Asks the spotter's script for an event by name ("GreenFlag", "Caution"...), its inputs (spotter.c, spec_son 10.5). */
void sound_commentary(const char *event, double input1, double input2, double input3);
/* The start of a session (Sound::Restart): 0 test day, 1-4 practice, 5 qualifying, 6 warmup, 7 race. */
void sound_session(int session);
/* The wet track (spec_meteo 5.1): over w_on 0.03 the dry rolling and skid sounds (17, 34) of every surface are the wet
   ones (18, 35), for every car heard. */
void sound_set_wet(int wet);
/* Thunder (spec_meteo 5.2): Ambient\thunder_<file>.wav (1..3) at volume 0..1, through the effects' bus. Returns 0
   when the file is not installed (the game's install has none): nothing is played, nothing is reported. */
int sound_thunder(int file, float volume);
/* The port's weather sounds (~Weather Sounds; the pack of packs/weather/, ~Weather Sounds Folder; not the game's): at a
   session's start, the rain's file found and, with storms, the thunders loaded; a thunder heard from a bolt `distance`
   metres away (under 1.5 km a thunderclap, beyond a rolling thunder; a variant of the pack drawn) at the storm's intensity
   (0 when none can be played); the rain's loop at the rain's share h (0 stops it), muffled inside the car. */
void sound_weather_session(int storms);
int sound_weather_thunder(float distance, float intensity);
void sound_weather_rain(float rain);
/* The chat box's new line (options\chatMessageIn.wav of SoundDir, sub_54AA40(4)); 0 when the file is not installed (the
   game's installation has none). */
int sound_chat_in(float volume);
/* A vehicle's sound by the game's number (0..60, the .sfx's), its priority (0..3), volume and pitch: the replay's class
   2, sub-type 0 events (sub_5AFDA0 on the replayed car); car 0 the player's, 1 + i the AI car i. */
void sound_vehicle_ask(int car, int id, int prio, float vol, float pitch);
/* The gear changes' and the hits' sounds asked (car, number, priority, volume and pitch before the driver's ratio): the
   replay's recorder writes them as the game's class 2, sub-type 0 events. */
void sound_set_vehicle_ask_hook(void (*hook)(int car, int id, int prio, float vol, float pitch));
/* Test word "soundlog[=N]": every N updates of the car heard, a line of its sounds (tyre inputs, each slot's volume and
   pitch), kept and handed to emit by sound_test_take (main thread). 0 stops. */
void sound_test_log(int every);
/* Port tool: the "prof engine:" line (the player's engine as the sound took it since the last line), reset. */
void sound_prof_line(char *out, size_t cap);
void sound_test_take(void (*emit)(const char *line));
/* Maps a TDF "Sound=" name (dry, grass, gravel, rumble...) to SOUND_SURF_*. */
int sound_surface(const char *tdf_sound, int wet);
