/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* Replay recorder and player of rFactor 1 (behaviour notes: docs/specs/spec_replay.md, completed by
   notes_replay.md (local notes)). The recorder takes each car's compact state at the cadence of Replay Fidelity,
   thins the other cars' samples in a 256-slice buffer with the game's tolerances, and writes the .Vcr file of the game
   (IRSR 1.05, gzip with Compress Replay) at the end of the session. The player reads such a file, or the last seconds
   of the recording (instant replay), and gives each car's interpolated state at the replay time. */

#define REPLAY_SLOTS 105

/* One car as the recorder samples it, filled by race.c from the public accessors of the physics and the AI (never
   from the physics' car structure). World space of the game; rot is column-major (car axes +x left, +y up, +z rear in
   world space). */
typedef struct ReplayCar {
    float pos[3];
    float rot[9];
    float vel[3];      /* world, m/s */
    float spin[3];     /* angular velocity in the car axes, rad/s */
    float susp[4];     /* LF RF LR RR: hub height from its modelled position, m (the port's reading of the field) */
    float wheel[4];    /* wheel rotation speed, rad/s */
    float engine;      /* rad/s */
    int gear;          /* -1 reverse, 0 neutral, 1.. */
    float throttle;    /* 0..1 */
    float brake;       /* 0..1 */
    float steer;       /* -1 left .. 1 right */
    int headlights;
    int in_pits;       /* in the pit lane */
    unsigned parts;    /* present parts: bits 0..3 wheels LF RF LR RR, 4 front wing, 5 rear wing, 6..17 DEBRIS0..11 */
    float lock;        /* front wheel angle at full steer, rad (drawing only, not in the file); 0 unknown */
    int no_spin;       /* 1: no angular velocity given; the recorder takes it from the pose of the last pass */
    int driver;        /* the current driver among the car's drivers, 0..3 (bits 18..19 of the second word) */
} ReplayCar;

/* Who drives what (spec_replay 3.5, 4.4). */
typedef struct ReplayEntry {
    char driver[32];
    char veh[32];      /* VEH file name, no folder */
    char skin[32];     /* second name of the entry (livery, uncertain) */
    unsigned char upgrade[8];
} ReplayEntry;

/* The game's 50-byte compact car state (spec_replay 3.1), the replay's and the multiplayer's (net.c): pack (acc: the
   world acceleration, only x and z kept) and unpack (brake 0 or 1, acc[1] 0; gear and lock not in the bytes). */
#define REPLAY_CAR_BYTES 50
void replay_car_pack(const ReplayCar *c, const float acc[3], unsigned char out[REPLAY_CAR_BYTES]);
void replay_car_unpack(const unsigned char in[REPLAY_CAR_BYTES], ReplayCar *c, float acc[3]);
/* An orientation as the replay packs it in 32 bits (the largest part of its quaternion left out). */
unsigned replay_quat_pack(const float rot[9]);
void replay_quat_unpack(unsigned w, float rot[9]);

/* Car source for the recorder: 0 when the slot is empty. */
typedef int (*ReplayCarFn)(int slot, ReplayCar *out);
typedef int (*ReplayEntryFn)(int slot, ReplayEntry *out);

typedef struct ReplayStart {
    const char *root;      /* game folder (ReplayDir is relative to it) */
    const char *gdb_path;  /* track: TrackName, SCN and AIW names */
    const char *rfm_file;  /* Game Description (*.rfm) */
    const char *season;    /* "" outside a championship */
    int session;           /* the exe's numbering: 0 test day, 1-4 practice, 5 qualifying, 6 warm-up, 7 race */
    int player_slot;
    int slots;             /* slots the car source answers for: 0 .. slots-1 */
    int start_minutes;     /* the session's time of day at its start, minutes after midnight (header, spec 8.2) */
    int sc_slot;           /* the safety car's slot (104), -1 none; asked of the car source as the other slots */
    ReplayCarFn car;
    ReplayEntryFn entry;
} ReplayStart;

/* ---------- recording ---------- */

/* Session start (sub_4524D0): records when Record Replays or Record Hotlaps is 1. Any recording still open is dropped
   without saving. */
void replay_begin(const ReplayStart *s);
/* Each session step, clock = session time (s). Samples, thinning, identity table every 0.15 s, buffer flushes. */
void replay_pass(double clock);
/* Events of the port (class 7, which the game neither records nor dispatches): a message of the HUD's message centre
   (penalties, flags, safety car), a body impact (point in car space, closing speed m/s). */
void replay_message(double clock, int slot, const char *text, int level);
void replay_impact(double clock, int slot, const float point[3], float speed);
/* The session's weather seed (the port's, weather.h WeatherSetup.seed; class 7, REPLAY_EV_WEATHER_SEED: the seed in 4
   bytes, the Weather mode in 1), written with the session's first weather state; replay_port_event finds the first port
   event of a kind in the file played (its payload copied, cap bytes at most): its size, -1 none. */
void replay_weather_seed(double clock, unsigned seed, int mode);
int replay_port_event(int kind, void *out, int cap);
/* Effects (spec_effets 15.2): a backfire (the game's vehicle event, class 1 / 0), a wall skid (port: position, normal,
   intensity), a car's compact effects state (the game's vehicle event, class 1 / 2: 6 or 16 bytes, vfx_compact,
   spec_effets_restants 2.3). */
void replay_backfire(double clock, int slot);
void replay_wallskid(double clock, int slot, const float data[7]);
void replay_fx_state(double clock, int slot, const unsigned char *state, int n);
/* A free object of the track (spec_circuits 4.8, spec_replay 10.2): class 0, sub-type = its type (0 cone, 1 post, 2 sign,
   3 wheel, 4 wing, 5 part), slot 255, the session in bits 24..26 and the object's replay state in bits 27..28 (the
   value before this write: 0 moved since the last one, 1 written already, 2 just launched), timed t. Payload of the
   game (24 bytes): its number, the position (x, z at 1/64 m, y at 1/128 m), the orientation (a quaternion, its
   largest part left out), the spin (1/8 or 1/4 rad/s) and the velocity (1/128 m/s). */
typedef struct ReplayObject {
    int number;
    int state;
    double t;
    float pos[3], rot[9], vel[3], spin[3];
} ReplayObject;
void replay_object(int type, const ReplayObject *o);
/* A piece's half the air tore off (~Part Torn Off By The Air, port.h; objects.c): the port's, class 7, sub-type
   REPLAY_EV_CHUNK (the game neither records nor dispatches it), its number (objects.c) and its state packed as an object's;
   read back by replay_object_read. */
void replay_chunk(const ReplayObject *o);
/* Decodes an object's event; its time is the element's (replay_event_time, during the event function). */
int replay_object_read(const void *data, int size, ReplayObject *out);
/* A timing line crossed by the car of slot (class 3, sub-type 6, spec_replay 10.3): the time into the lap at that line
   (-1 unknown), the crossing's session time, the lap (0.., laps done), the line (1 end of sector 1, 2 end of sector 2,
   0 the lap's end), the car's fuel over its tank at the crossing (the 11th byte, rounded x 255: the lap's fuel of the
   results, sub_46C6F0). The replay texts of the studio read them back. */
void replay_lap(double clock, int slot, float into_lap, float crossing, int lap, int line, float fuel);
/* The field's order (replay slots, the leader first) when it changes (class 3, sub-type 5). */
void replay_standings(double clock, const unsigned char *slots, int n);
/* A vehicle's sound as the game records it (class 2, sub-type 0, 3 bytes; sub_5AFE80, sub_5AFFF0, sub_491270): the
   number in the .sfx's table, its priority (0..3), volume (0..1, at 1/31) and pitch (0.25..4, at 1/136.27). */
void replay_vehicle_sound(double clock, int slot, int id, int prio, float vol, float pitch);
/* The weather's state (class 1, sub-type 4, 14 bytes, sub_5C1D20) and the clouds' maps (class 1, sub-type 5, two names,
   sub_5C1AF0), the storms' lightning (class 1, sub-type 6) and thunder (class 2, sub-type 1): one byte, value x 255
   truncated (sub_5C3C80). */
void replay_weather(double clock, const unsigned char state[14]);
void replay_sky(double clock, const char *clouds_s, const char *clouds_r);
void replay_storm(double clock, int thunder, float value);
/* A car's repair at its stop (class 5, sub-type 1 for the full repair, else 0; sub_560670): the header alone, as the game
   writes it; its reading trims the body's dents to 7.5 cm (sub_58FDC0). */
void replay_repair(double clock, int slot, int full);
/* A car reset in its garage (class 1, sub-type 8, 4 bytes: the reset's clock as a float; sub_590210 with its first
   argument 0: the return to the monitor, the getting in): its reading, as live, repairs the whole body (sub_58FEB0). */
void replay_body_reset(double clock, int slot);
/* A deformation of a car's body (class 1, sub-type 7, 10 bytes; sub_5A5250 -> sub_58FB40): the point in the car's space
   (x / 2, y / 1.5, z / 3.5 at 1/127), the deformation's vector at 1/127 (its length the dent's depth, m) and the float
   the body keeps its operations in order of (the session time of the hit). */
void replay_deform(double clock, int slot, const float point[3], const float vec[3], float key);
/* A car's hubs moved or mended (~Hub Damage, port.h: the port's, class 7, sub-type REPLAY_EV_HUB, which the game neither
   records nor dispatches): REPLAY_HUB_FLOATS floats as written: for each wheel its shift (3), its toe and camber, its set
   (physics.h PhysHub), the time its car's physics keeps the change by, then its pieces half torn off (~Part Half Torn
   Off: PhysHub.semi's bits in the float's place), then the halves the air tore off (~Part Torn Off By The Air:
   PhysHub.cut's bits in the float's place). Given back as REPLAY_EV_HUB (an older event of 25 floats: none hanging; of 26:
   no half torn off). */
#define REPLAY_HUB_FLOATS 27
void replay_hub(double clock, int slot, const float data[REPLAY_HUB_FLOATS]);
/* A record of a car's soft pieces (~Soft Pieces, ~Part Torn Off By The Air, port.h: the port's, class 7, sub-type
   REPLAY_EV_SOFT, which the game neither records nor dispatches; spin.h spin_car_soft_capture): its bytes in pieces of
   at most 112, each led by the record's number for its slot (a byte) and the piece's place and count (4 bits each);
   given back piece by piece as REPLAY_EV_SOFT (race.c puts them together). Slot 255: the session's marker (it carries
   the records). 1 when every piece went to the recording (none before its first pass). */
#define REPLAY_SOFT_PIECE 110
int replay_soft(double clock, int slot, const void *rec, int size);
/* ~Standing Water's ponds (the port's, class 7, sub-type REPLAY_EV_WATER, slot 255, which the game neither records nor
   dispatches): water.h water_record's bytes (a check of the map, then each pond whose fill changed), up to 112. */
void replay_water(double clock, const unsigned char *data, int size);
/* ~Dry Line's surface (the port's, class 7, sub-type REPLAY_EV_DRY, slot 255): water.h water_surface_record's bytes (a check
   of the map, then the cells whose wetness changed, as runs), up to 112. */
void replay_dry(double clock, const unsigned char *data, int size);
/* Waits for a .Vcr still being written (~Replay Save Thread). */
void replay_flush(void);
/* The player's best lap so far, session times of its start and end (hotlap file). */
void replay_hotlap(float lap_start, float lap_end);
/* Session end (sub_452860): hotlap file, then the .Vcr when it is a race (or Save All Replay Sessions, or force) of 5 s
   at least, renamed into the track's numbered set; the working stream is closed. */
void replay_end(int is_race, int force);
/* The messages the game shows while replay_end writes ("Saving Hotlap", "Saving Replay", spec_replay 4.1): fn is called
   just before each file is written (the main loop draws a frame with it; the write itself takes a while). */
void replay_on_notice(void (*fn)(const char *text));
int replay_recording(void);
/* Time of the oldest recorded sample (instant replay start bound), -1 without recording. */
double replay_record_start(void);
/* One line about the recording or the last save for the test log (0 when nothing). */
int replay_debug_line(char *out, size_t cap);
/* The "prof replay:" line (port tool, every block of measures): the recorder's passes and its writes to the working
   stream since the last line (frames: the block's frames), the memory the recorder and the playback hold. */
void replay_prof_line(char *out, size_t cap, int frames);

/* ---------- playback ---------- */

/* Speed commands (sub_44B060): time moves by -4, -1, -1/8, 0, 1/8, 1, 4 frame times. */
enum { REPLAY_FAST_REWIND, REPLAY_REWIND, REPLAY_SLOW_REWIND, REPLAY_PAUSE, REPLAY_SLOW, REPLAY_PLAY, REPLAY_FAST_FORWARD };

/* A car at the replay time: positions linear, orientation by quaternions carried by the recorded angular velocities
   (spec_replay 6.5); the rest from the samples. ok is 0 when the slot has no sample. */
typedef struct ReplayView {
    int ok;
    float pos[3], rot[9], vel[3];
    float susp[4], wheel[4], roll[4];  /* hub height, rotation speed, rotation angle (integrated) */
    float engine;                      /* rad/s */
    int gear;
    float throttle, brake, steer, lock;
    int headlights, in_pits;
    unsigned parts;
    int driver;                        /* the current driver's index */
} ReplayView;

/* Instant replay (sub_44AB70): from max(now - Instant Replay Length, recording start) to now, bounded; letterbox
   closing in 0.75 s when letterbox is 1. 0 when nothing is recorded. */
int replay_instant_start(double now, int letterbox);
/* The end (sub_44AD50): the bars open in 1.125 s, then replay_instant_state() returns 3. */
void replay_instant_finish(void);
/* 0 none, 1 playing, 2 ending (bars opening), 3 over (the caller resumes the session and calls replay_instant_close). */
int replay_instant_state(void);
void replay_instant_close(void);
/* Tests (the word "softrate=X"): the instant replay's play (REPLAY_PLAY) at X times the real time instead of the
   game's x1, for speeds the game does not have (x0.5, x2); 0 the game's. */
void replay_test_rate(float rate);
/* Letterbox closed fraction, 0..1 (each bar 10 % of the screen height at 1). */
float replay_letterbox(void);
/* Help bar of the instant replay (sub_4371A0): fill = 1 - (now - replay time) / Instant Replay Length. */
float replay_progress(void);

/* A .Vcr for the replay page: header read (tracks, cars) without the frames. */
typedef struct ReplayFileInfo {
    char rfm[64], season[64], scn[64], aiw[64]; /* scn, aiw: the files' names with their extension */
    int player_slot, session, entries, start_min;
    int slot[REPLAY_SLOTS];
    ReplayEntry entry[REPLAY_SLOTS];
    float start, end;
    int frames, items, clips;
    long bytes;            /* file size on disk */
} ReplayFileInfo;
int replay_file_info(const char *path, ReplayFileInfo *out);
/* Loads the whole file for playback (sub_452240): the decompressed copy goes to the working stream (memory with
   Record To Memory, else _vcr<n>.tmp in ReplayDir), the frames are indexed, the studio's block read (studio.h), the
   studio active; the time is at the start, paused. */
int replay_file_open(const char *root, const char *path);
/* Leaving the replay (sub_4513A0): with a timeline, the file is written again with it ("Saving Replay"). */
void replay_file_close(void);
int replay_file_active(void);
/* The file played: its path (Save As proposes its name). */
const char *replay_loaded_path(void);
/* Save (name 0: the file played) and Save As (<ReplayDir><name>.Vcr; an existing one only with overwrite, else -1):
   sub_44C470. 1 written. */
int replay_studio_save(const char *root, const char *name, int overwrite);
/* The studio placed its time (studio_seek, then the replay at that time until the next frame maps it). */
struct StudioCamera;
int replay_studio_seek(double t);
/* The active camera, given each frame by race.c: a new timeline's clip takes it (sub_5455E0). */
void replay_studio_camera(const struct StudioCamera *cam);
/* The replay's place of a car (the recorded standings), 0 none; its timing texts (sub_44A730): the line driven to (1, 2,
   0 the lap's; -1 none), the lap (1..; -1), times into the sector / the sector's time, into the lap / the lap's time
   (-1 none). */
int replay_place(int slot);
/* The upgrade code of a slot's entry in the file played; 0 none. */
int replay_upgrade_code(int slot, unsigned char code[8]);
void replay_lap_info(int slot, int *sector, int *lap, float *sec_t, float *sec_ref, float *lap_t, float *lap_ref);
/* Replay Wraparound: past an end the time goes to the other end, else it stops there and pauses. */

/* Any playback (instant or file). */
int replay_playing(void);
void replay_command(int cmd);
int replay_current_command(void);
/* Real (frame) time dt: the replay time moves by the command; events of the frames crossed are given to fn (the last
   1.667 s of the move at most, 1023 per call). */
typedef void (*ReplayEventFn)(int slot, int kind, const void *data, int size);
void replay_step(float dt, ReplayEventFn fn);
double replay_time(void);
void replay_range(double *start, double *end);
/* Jumps to a time (paused), as RF_TOSTART / RF_TOEND. */
void replay_seek(double t);
int replay_view(int slot, ReplayView *out);
/* Events given back to the event function: the port's (class 7: messages, impacts), the game's in the port's form: an
   effects state (REPLAY_EV_FX, 6 bytes), a wall skid (REPLAY_EV_WALLSKID: position, normal, amount), sparks
   (REPLAY_EV_SPARKS: a point of the car, a direction, an intensity), a contact (REPLAY_EV_CONTACT: the sound, its kind,
   volume, pitch, the other party); a free object's event as REPLAY_EV_OBJECT + its type, another vehicle event as
   REPLAY_EV_VEHICLE + its sub-type (0: backfire). */
/* The game's sky and weather (REPLAY_EV_WEATHER: its 14 bytes as written, replay_weather; REPLAY_EV_SKY: the two cloud
   maps' names, NUL-separated), its storms (REPLAY_EV_LIGHTNING, REPLAY_EV_THUNDER: one float 0..1), a car's repair at
   its stop (REPLAY_EV_REPAIR: a float amount and an int, 1 the full repair). */
enum {
    REPLAY_EV_MESSAGE = 1, REPLAY_EV_IMPACT = 2, REPLAY_EV_WALLSKID = 3, REPLAY_EV_FX = 4, REPLAY_EV_SPARKS = 5,
    REPLAY_EV_CONTACT = 6, REPLAY_EV_HUB = 7, REPLAY_EV_WEATHER_SEED = 8, REPLAY_EV_CHUNK = 9, REPLAY_EV_WATER = 10, REPLAY_EV_SOFT = 11, REPLAY_EV_DRY = 12, REPLAY_EV_WEATHER = 16, REPLAY_EV_SKY = 17, REPLAY_EV_LIGHTNING = 18, REPLAY_EV_THUNDER = 19,
    REPLAY_EV_REPAIR = 20, REPLAY_EV_VEHICLE = 32, REPLAY_EV_OBJECT = 64
};
/* The file played has the game's vehicle sounds (class 2, sub-type 0: gear changes, hits): the replayed cars' sounds come
   from them only, as in the game (its replayed vehicles run no physics to change gear). */
int replay_vehicle_sounds(void);
/* The time of the event being given (during the event function). */
double replay_event_time(void);
/* Every loaded event with from < t <= to, whatever their number (a seek, the start of an instant replay). */
void replay_events(double from, double to, ReplayEventFn fn);

/* ---------- ReplayDir ---------- */

/* ReplayDir of Config.ini (ConfigOverrides of the rFm) under the port's own folder for the game folder root
   (plat_own_root: root on the Vita, run/ on the PC but in an Open-rFactor copy), absolute, ending with '/'. */
void replay_dir(const char *root, char *out, size_t cap);
/* The session's replay this program wrote last (its .Vcr, after the numbering of Number Track Replays), "" none: the
   file a server gives for the game's REPLAYFILE (the Request Replay button, spec_multijoueur 14). */
const char *replay_last_file(void);
/* The *.Vcr files of ReplayDir, sorted by name; names NUL-separated in one malloc'd block. Returns the count. */
int replay_list(const char *root, char **names);
/* At boot: _vcr*.tmp of ReplayDir older than two days are deleted. */
void replay_clean_temp(const char *root);
