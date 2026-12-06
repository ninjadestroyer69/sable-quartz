/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sound.h"

#include "audio.h"
#include "common.h"
#include "fsutil.h"
#include "glview.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "rfm.h"
#include "settings.h"
#include "sndfmt.h"
#include "spotter.h"
#include "vehrefs.h"

#include <math.h>
#include <strings.h>

#define TWO_OVER_PI 0.63661977f
/* Voices below this are stopped rather than mixed. */
#define SILENT (1.0f / 512.0f)

typedef struct Snd {
    AudioSample *s;
    float gain;
} Snd;

/* The 61 sounds of the game's vehicle (spec_son 1), by their numbers. */
enum {
    VS_COAST = 0, VS_POWER = 5, VS_TRANNY = 10, VS_WIND = 14, VS_BRAKE_LO = 15, VS_BRAKE_HI = 16, VS_ROAD = 17,
    VS_ROAD_OWN = 23, VS_SHIFT_UP = 24, VS_SHIFT_DOWN = 27, VS_BACKFIRE = 30, VS_SCRUB = 33, VS_SKID = 34, VS_SCRAPE = 39,
    VS_HIT_WALL = 40, VS_HIT_CAR = 45, VS_HIT_CONE = 50, VS_HIT_OWN = 51, VS_STARTING = 52, VS_STARTER = 53,
    VS_LIMITER = 54, VS_LAUNCH = 55, VS_FIRE = 56, VS_HORN = 57, VS_TC = 58, VS_MIRROR = 59, VS_SEAT = 60, VS_SOUNDS = 61
};

/* Distance groups of the .sfx: engine layers and horn; gearbox, shifts, backfires, starter, toggles and traction
   control; everything else (spec_son 1). */
enum { GRP_ENGINE, GRP_SHIFT, GRP_OTHER, GRPS };

/* A voice of the game's sound system (spec_son 2.3): one sample that sounds from a point, through a place of the
   voices' pool while it plays. flags: the game's (1 no Doppler, 4 with 8 centred, 8 no distance, 16 a loop that starts
   anywhere in its sample). k, b, shape: the attenuation x = k d + b. */
enum { VF_NO_DOPPLER = 1, VF_CENTRE = 4, VF_FLAT = 8, VF_RANDOM_START = 16 };
typedef struct Voice3 {
    AudioSample *s;
    float gain;
    float k, b, shape;
    unsigned char loop, flags;
    short handle;
    float pos[3], vel[3], vol, pitch;
} Voice3;

/* The pool: "Maximum Effects" places (spec_son 2.3). av: the mixer's voice; prio and dist: the last request's. */
#define POOL_MAX 64
typedef struct Handle {
    Voice3 *v;
    int av, prio;
    float dist;
    float gain, pan; /* as last applied (voice_apply): the test word "soundlog" writes them */
    unsigned char pending;
} Handle;

typedef struct Memo {
    char rel[SFX_PATH];
    AudioSample *s;
} Memo;

static int g_ready;
static char g_root[PATH_CAP];
static char g_sound_dir[PATH_CAP];
/* VehicleSound (Config.ini, the rFm's ConfigOverrides; spec_reglages 4): the folder the samples of a vehicle's .sfx
   are named from. SoundDir is the audio engine's own (ambience, pit, defaults). The two are the same folder in the
   game's Config.ini; RallyWorld 4.0 moves SoundDir alone to GameData\Sounds\RW\ while its .sfx files keep naming
   their samples from GameData\Sounds\ ("RW\Lancia_Stratos\in_on_4220.wav"). Reading them from SoundDir found none of
   its engines: no engine sound with any RallyWorld car. */
static char g_vehicle_dir[PATH_CAP];
static char g_ui_dir[PATH_CAP];
static char g_music_dir[PATH_CAP];
static float g_time;
static unsigned g_seed = 0x2545F491u;

/* The music list (spec_son 8): the folder's .wav files then its .mp3 files, played in that order from a track drawn
   once; the fade: 0 none, 1 in, 2 out, at rate per second. */
static char (*g_tracks)[64];
static int g_track_count, g_track_cap;
static int g_track_next = -1;
static int g_music_on, g_music_was, g_music_fade;
static float g_music_vol, g_music_rate, g_music_fade_next;

static const Gizmo *g_hover;

/* A vehicle's sounds (spec_son 1): its .sfx and its upgrade levels' SFX= lines read over the game's defaults, and the
   samples of its 61 sounds, inside and outside. One bank per .sfx and upgrade lines of the field; a view's samples are
   read when the bank is made, or (port, ~Lazy Inside Sounds) when a camera first rides in a car of the bank. */
typedef struct Bank {
    char key[PATH_CAP];    /* the car's .sfx ("" the defaults alone) */
    char *text;            /* what was read over the defaults: the .sfx and the SFX= lines (phys_sfx_text), 0 none */
    char sfx_dir[PATH_CAP], veh_dir[PATH_CAP];
    Sfx sfx;
    Snd snd[SFX_VIEWS][VS_SOUNDS];
    int layers[SFX_VIEWS][2];
    unsigned char have[SFX_VIEWS];
    SfxAtten atten[GRPS];  /* the distance groups as they stood once this .sfx was read */
} Bank;
static Bank **g_banks;
static int g_bank_count, g_bank_cap;
static Memo *g_memo;
static int g_memo_count, g_memo_cap;
/* The game's three distance groups are globals its .sfx reader writes (spec_son 1): a file that leaves them out keeps
   those of the file read before it. */
static SfxAtten g_atten[GRPS] = {{75.0f, 0.5f, 2.5f}, {70.0f, 0.5f, 2.5f}, {20.0f, 0.5f, 2.5f}};
/* default.sfx as the game reads it (sub_5B2460): <VehiclesDir>default.sfx, the series' VehiclesDir (its
   ConfigOverrides, else Config.ini's), tried at each vehicle's load until one is read, then kept for the run whatever
   the series (its flag, byte_B216D0, is never cleared). Until one is read there are no defaults. */
typedef struct Dflt {
    int have;
    char path[PATH_CAP];
    Sfx sfx;
} Dflt;
static Dflt g_dflt;

/* One request of a sound for the frame (spec_son 2.1). */
typedef struct Ask {
    unsigned char on, has_pt;
    signed char prio;
    float vol, pitch, pt[3];
} Ask;

/* A vehicle's sound object: slot 0 the player's car, 1 + i the AI car i. */
typedef struct Veh {
    Bank *bank;
    char veh[PATH_CAP];     /* the .veh its bank was read for */
    int loaded, present, was_present;
    int player;             /* the player's car: its volume ratio, its engine mix, engine priority 3 */
    int type0;              /* on the player's physics: every request one priority higher */
    float ratio;            /* Player / Other Volume Ratio, as it stood when the vehicle's sounds were read */
    int view;
    float pos[3], rot[9], vel[3];
    float rpm, throttle, idle_rpm, max_rpm;
    float shaft_rpm, torque;
    float engine_vol;
    int gear, gear_known;
    Ask ask[VS_SOUNDS];
    unsigned char touched[VS_SOUNDS];
    Voice3 voice[VS_SOUNDS];
} Veh;
static Veh **g_veh;
static int g_veh_cap;
static int g_heard = -1;    /* the vehicle the camera follows (tyres, wind, brakes; spec_son 3) */

static Handle g_pool[POOL_MAX];
static int g_pool_n = 16;
/* The listener (spec_son 2.4, 13.6): its point (the camera, or its ListenerPos), its horizontal right, its velocity
   (the watched car's for the vehicle's cameras, else from the camera's own moves: at, the eye), the camera's
   ListenerVol (vol, a factor of every voice's gain). */
static struct {
    float pos[3], right[3], vel[3], fwd[3];
    float at[3], seen[3], given_vel[3];
    double seen_t;
    int valid, inside, vel_given;
    float vol;
} g_ear = {.vol = 1.0f};
static int g_car_mode = SOUND_CAR_DRIVING;
static double g_car_clock;
static float g_last_backfire = -10.0f;

/* Ambient emitters (spec_son 7): the scene's Special2 objects. */
typedef struct Emitter {
    int type;
    float pos[3], period, timer;
    int index;
    Voice3 voice[3];
} Emitter;
static Emitter *g_emit;
static int g_emit_count, g_emit_cap;
static float g_crowd_level = 0.25f, g_crowd_timer;
/* The session (0 test day, 1..4 practice, 5 qualifying, 6 warm-up, 7 race): the crowd's level. */
static int g_session = 7;
static int g_race_phase;
static float g_race_value;
static int g_track_loaded;
static Voice3 g_light_red, g_light_green, g_screenshot;
static float g_light_pos[3];
static AudioSample *g_race_start, *g_wheelgun[3];
/* Ambient\thunder_1..3.wav (spec_meteo 5.2): not installed with the game; null when absent. */
static AudioSample *g_thunder[3];
/* The port's weather sounds (sound_weather_*): the thunders loaded, the rain's stream and its file. */
#define WX_CLAPS 8
#define WX_ROLLS 5
static AudioSample *g_wx_clap[WX_CLAPS], *g_wx_roll[WX_ROLLS];
static int g_wx_clap_n, g_wx_roll_n, g_wx_loaded, g_wx_rain_on;
static float g_wx_rain_vol;
static unsigned g_wx_rs = 0x2C1B3C6Du;
static char g_wx_rain_path[PATH_CAP];
/* The pit ambience (Pit\pitSounds.mp3), played as a stream (port memory measure: decoded whole it took 30 MiB of the
   heap with RallyWorld's file, a 4 MiB MP3; the game's own installation has none). */
static char g_pit_path[PATH_CAP];
static int g_pit;

static float clamp01(float v) {
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static float rnd(void) {
    g_seed = g_seed * 1664525u + 1013904223u;
    return (float)(g_seed >> 8) / 16777216.0f;
}

static float rnd_signed(void) {
    return rnd() * 2.0f - 1.0f;
}

static int ini_value(const char *text, const char *key, char *out, size_t cap) {
    const char *line = text;
    size_t klen = strlen(key);
    while (line && *line) {
        const char *end = strchr(line, '\n');
        while (*line == ' ' || *line == '\t') line++;
        if (strncasecmp(line, key, klen) == 0) {
            const char *p = line + klen;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') {
                size_t n = 0;
                p++;
                while (*p == ' ' || *p == '"') p++;
                while (p[n] && p[n] != '\r' && p[n] != '\n' && p[n] != '"' && !(p[n] == '/' && p[n + 1] == '/')) n++;
                if (n >= cap) n = cap - 1;
                memcpy(out, p, n);
                out[n] = 0;
                str_copy(out, cap, str_trim(out));
                return out[0] != 0;
            }
        }
        line = end ? end + 1 : 0;
    }
    return 0;
}

/* Config.ini folders such as "GAMEDATA\SOUNDS\", resolved case-insensitively under the root. */
static void config_dir(const char *config, const char *key, const char *fallback, char *out, size_t cap) {
    char rel[128];
    size_t n;
    (void)config;
    /* The current rFm's ConfigOverrides, else Config.ini (spec_reglages E.4). */
    if (!rfm_config_value(g_root, key, "", rel, sizeof(rel)) || !rel[0]) {
        str_copy(rel, sizeof(rel), fallback);
    }
    n = strlen(rel);
    while (n > 0 && (rel[n - 1] == '\\' || rel[n - 1] == '/')) rel[--n] = 0;
    if (!resolve_from(g_root, rel, out, cap) && !resolve_from(g_root, fallback, out, cap)) {
        snprintf(out, cap, "%s/%s", g_root, fallback);
    }
}

static int has_ext(const char *name, const char *ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n > e && strcasecmp(name + n - e, ext) == 0;
}

static int list_dir(const char *dir, const char *ext, char names[][64], int max) {
    int fd = plat_dir_open(dir);
    PlatDirEntry ent;
    int count = 0;
    if (fd < 0) return 0;
    memset(&ent, 0, sizeof(ent));
    while (count < max && plat_dir_read(fd, &ent) > 0) {
        if (!ent.st.is_dir && has_ext(ent.name, ext) && strlen(ent.name) < 64) {
            str_copy(names[count++], 64, ent.name);
        }
        memset(&ent, 0, sizeof(ent));
    }
    plat_dir_close(fd);
    return count;
}

static AudioSample *sound_file(const char *rel, int group) {
    char path[PATH_CAP];
    if (!resolve_from(g_sound_dir, rel, path, sizeof(path))) return 0;
    return audio_sample(path, group);
}

/* ---- the spotter's events (spotter.c) ---- */

void sound_commentary(const char *event, double input1, double input2, double input3) {
    if (g_ready) spotter_event(event, input1, input2, input3, 0);
}

/* The start of a session (the game's Sound::Restart): the crowd's session, the spotter's events. */
void sound_session(int session) {
    g_session = session;
    if (g_ready) spotter_restart();
}

/* ---- init / frame ---- */

/* The music list (spec_son 8): the folder's .wav files, then its .mp3 files; the first track played is drawn once.
   Both play through the stream (a PCM .wav as it is, audio.c). */
static void music_list(void) {
    static const char *const ext[2] = {".wav", ".mp3"};
    int e;
    g_track_count = 0;
    for (e = 0; e < 2; e++) {
        int fd = plat_dir_open(g_music_dir);
        PlatDirEntry ent;
        if (fd < 0) continue;
        memset(&ent, 0, sizeof(ent));
        while (plat_dir_read(fd, &ent) > 0) {
            if (!ent.st.is_dir && has_ext(ent.name, ext[e]) && strlen(ent.name) < 64) {
                if (g_track_count == g_track_cap) {
                    int cap = g_track_cap ? 2 * g_track_cap : 32;
                    char (*nt)[64] = realloc(g_tracks, (size_t)cap * sizeof(*nt));
                    if (!nt) break;
                    g_tracks = nt;
                    g_track_cap = cap;
                }
                str_copy(g_tracks[g_track_count++], 64, ent.name);
            }
            memset(&ent, 0, sizeof(ent));
        }
        plat_dir_close(fd);
    }
    g_track_next = g_track_count > 0 ? (int)(rnd() * (float)g_track_count) % g_track_count : -1;
}

int sound_init(const char *root) {
    uint8_t *config = 0;
    size_t size = 0;
    char path[PATH_CAP];
    char names[48][64];
    int i, count;
    if (g_ready) return 1;
    str_copy(g_root, sizeof(g_root), root);
    for (i = 0; i < POOL_MAX; i++) g_pool[i].av = -1;
    g_light_red.handle = g_light_green.handle = g_screenshot.handle = -1;
    if (!audio_init()) return 0;
    if (find_ci(root, "Config.ini", path, sizeof(path))) read_file(path, &config, &size);
    config_dir((char *)config, "SoundDir", "GameData\\Sounds", g_sound_dir, sizeof(g_sound_dir));
    config_dir((char *)config, "VehicleSound", "GameData\\Sounds", g_vehicle_dir, sizeof(g_vehicle_dir));
    config_dir((char *)config, "OptionsSounds", "UIData\\UISounds", g_ui_dir, sizeof(g_ui_dir));
    config_dir((char *)config, "MusicDir", "Music", g_music_dir, sizeof(g_music_dir));
    count = list_dir(g_ui_dir, ".wav", names, 48);
    for (i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "%s/%.63s", g_ui_dir, names[i]);
        audio_sample(path, AUDIO_GROUP_UI);
    }
    music_list();
    spotter_load(root);
    free(config);
    g_ready = 1;
    return 1;
}

void sound_config_changed(void) {
    if (!g_ready) return;
    config_dir(0, "SoundDir", "GameData\\Sounds", g_sound_dir, sizeof(g_sound_dir));
    config_dir(0, "VehicleSound", "GameData\\Sounds", g_vehicle_dir, sizeof(g_vehicle_dir));
    config_dir(0, "MusicDir", "Music", g_music_dir, sizeof(g_music_dir));
    music_list();
    /* The script follows the mod's CommentaryDir / CommentarySeries / CommentaryFile. */
    spotter_load(g_root);
}

/* The chat's sound (sound_chat_in), read at the first line. */
static AudioSample *g_chat_in;
static int g_chat_tried;

void sound_files_changed(void) {
    char names[48][64], path[PATH_CAP];
    int i, count;
    if (!g_ready) return;
    sound_car_unload();
    audio_free_group(AUDIO_GROUP_CAR2);
    audio_free_group(AUDIO_GROUP_UI);
    g_chat_in = 0;
    g_chat_tried = 0;
    count = list_dir(g_ui_dir, ".wav", names, 48);
    for (i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "%s/%.63s", g_ui_dir, names[i]);
        audio_sample(path, AUDIO_GROUP_UI);
    }
}

void sound_series_refresh(char *out, size_t cap) {
    char was[PATH_CAP];
    if (out && cap) out[0] = 0;
    if (!g_ready) return;
    /* The game reads its menus' sounds once, by name, when its options object reads the OSC (sub_4EF050 -> sub_510150
       -> sub_50F1C0 / sub_50F9F0 -> sub_511CC0, from OptionsSounds then), and keeps each name's (sub_5110C0): a series
       chosen afterwards sets OptionsSounds (sub_493B00) and no sound is read again. The port reads them at its start
       with the profile's series (sound_init): with the port's choice, again with the new one's. */
    str_copy(was, sizeof(was), g_ui_dir);
    config_dir(0, "OptionsSounds", "UIData\\UISounds", g_ui_dir, sizeof(g_ui_dir));
    sound_files_changed();
    if (out && cap)
        snprintf(out, cap, "the menus' sounds read again from %s (%s)", g_ui_dir, strcmp(was, g_ui_dir) != 0 ? "another folder" : "the same folder");
}

void sound_shutdown(void) {
    if (!g_ready) return;
    sound_car_unload();
    sound_track_unload();
    audio_shutdown();
    spotter_free();
    g_ready = 0;
}

/* The music (spec_son 8; sub_54AC60, sub_54ACD0, sub_54AE40, sub_54AEB0 as landmarks): it plays in the menus while
   "Music Volume" is above 0, the list's next track after each one. The first time it comes in over 3 s; when a track
   loads it goes out over 1 s and stops; back in the menus it starts again at once with the next track. The player
   file's "Music" key has no reader in the game. */
static void music_update(float dt) {
    float level = settings_value("Music Volume", 0.35f);
    int allowed = level > 0.0f && g_track_count > 0;
    if (!allowed) {
        if (audio_stream_busy(AUDIO_STREAM_MUSIC)) audio_stream_stop(AUDIO_STREAM_MUSIC);
        g_music_was = 0;
        return;
    }
    if (g_music_on && !g_music_was) {
        /* Into the menus: at once at its volume, or the first time from silence over 3 s (the kiosk's session: from
           silence over its time). */
        static int first = 1;
        float secs = g_music_fade_next > 0 ? g_music_fade_next : 3.0f;
        int quiet = first || g_music_fade_next > 0;
        g_music_fade = quiet ? 1 : 0;
        g_music_rate = level / secs;
        g_music_vol = quiet ? 0.0f : level;
        first = 0;
        g_music_fade_next = 0;
    } else if (!g_music_on && g_music_was) {
        g_music_fade = 2;
        g_music_rate = g_music_vol;
    }
    g_music_was = g_music_on;
    if (g_music_fade == 1) {
        g_music_vol += g_music_rate * dt;
        if (g_music_vol >= level) {
            g_music_vol = level;
            g_music_fade = 0;
        }
    } else if (g_music_fade == 2) {
        g_music_vol -= g_music_rate * dt;
        if (g_music_vol <= 0) {
            g_music_vol = 0;
            g_music_fade = 0;
            audio_stream_stop(AUDIO_STREAM_MUSIC);
        }
    } else if (g_music_on) {
        g_music_vol = level;
    }
    audio_stream_volume(AUDIO_STREAM_MUSIC, g_music_vol);
    if (g_music_on && !audio_stream_busy(AUDIO_STREAM_MUSIC)) {
        char path[PATH_CAP];
        int tries;
        for (tries = 0; tries < g_track_count; tries++) {
            const char *name = g_tracks[g_track_next];
            g_track_next = (g_track_next + 1) % g_track_count;
            if (!has_ext(name, ".mp3") && !has_ext(name, ".wav")) continue;
            snprintf(path, sizeof(path), "%s/%.63s", g_music_dir, name);
            audio_stream_play(AUDIO_STREAM_MUSIC, path, AUDIO_BUS_MUSIC, g_music_vol, 0);
            break;
        }
    }
}

/* Timed on the clock rather than the caller's nominal dt, so spacing and fades keep their length at any frame rate. */
void sound_update(float dt) {
    static uint64_t last;
    uint64_t now = thread_now_us();
    float fx;
    if (!g_ready) return;
    if (last && now > last) dt = fminf((float)(now - last) * 1e-6f, 0.25f);
    last = now;
    g_time += dt;
    fx = clamp01(settings_value("SoundFX Volume", 1.0f));
    /* The vehicles' and the ambience's voices carry their own volumes (SoundFX Volume, Engine Volume, the ratios). */
    audio_bus_volume(AUDIO_BUS_UI, fx);
    audio_bus_volume(AUDIO_BUS_FX, 1.0f);
    audio_bus_volume(AUDIO_BUS_AMBIENT, 1.0f);
    audio_bus_volume(AUDIO_BUS_ENGINE, 1.0f);
    audio_bus_volume(AUDIO_BUS_MUSIC, 1.0f);
    audio_bus_volume(AUDIO_BUS_VOICE, settings_value("Spotter Volume", 1.0f));
    music_update(dt);
    if (g_track_loaded && g_pit) {
        /* The pit lane's sounds at the monitor (spec_son 7): a stream at SoundFX Volume x Pit Volume. */
        float pit = g_car_mode == SOUND_CAR_MONITOR ? fx * settings_value("Pit Volume", 0.5f) : 0.0f;
        if (pit > SILENT && !audio_stream_busy(AUDIO_STREAM_PIT)) audio_stream_play(AUDIO_STREAM_PIT, g_pit_path, AUDIO_BUS_AMBIENT, pit, 1);
        else if (pit <= SILENT && audio_stream_busy(AUDIO_STREAM_PIT)) audio_stream_stop(AUDIO_STREAM_PIT);
        else if (pit > SILENT) audio_stream_volume(AUDIO_STREAM_PIT, pit);
    }
}

/* ---- menus ---- */

void sound_ui(const Gizmo *g, int event) {
    char path[PATH_CAP];
    if (!g_ready || !g || event < 0 || event >= GIZMO_SOUNDS || !g->sounds[event][0]) return;
    snprintf(path, sizeof(path), "%s/%s", g_ui_dir, g->sounds[event]);
    audio_play(audio_sample(path, AUDIO_GROUP_UI), AUDIO_BUS_UI, 1.0f, 0, 1.0f, 0);
}

void sound_ui_hover(const Gizmo *g) {
    if (g == g_hover) return;
    g_hover = g;
    if (g) sound_ui(g, SOUND_UI_FOCUS);
}

void sound_menu_music(int on) {
    g_music_on = on;
}

/* The kiosk's session (sub_54AC60 then sub_54AE40(3), spec_petits_systemes 9): the music started from silence, coming
   in over secs, from the next frame it is on (g_music_fade_next). */
void sound_music_fade_in(float secs) {
    g_music_fade_next = secs > 0 ? secs : 0.001f;
}

/* ---- voices and their pool (spec_son 2.3; sub_549700, sub_549200, sub_547ED0 as landmarks) ---- */

static void voice_init(Voice3 *v, AudioSample *s, float gain, int loop, int flags) {
    memset(v, 0, sizeof(*v));
    v->s = s;
    v->gain = gain;
    v->loop = (unsigned char)loop;
    v->flags = (unsigned char)flags;
    v->handle = -1;
    /* A voice nobody gave a range: Range 100, Ambient 2.5, Shape 0.5 (the game's constructor). */
    v->k = 0.01f;
    v->b = 0.975f;
    v->shape = 0.5f;
}

static void voice_range(Voice3 *v, float range, float shape, float ambient) {
    v->k = range > 0 ? 1.0f / range : 1.0f;
    v->b = 1.0f - v->k * ambient;
    v->shape = shape;
}

static void voice_stop(Voice3 *v) {
    Handle *h;
    if (v->handle < 0) return;
    h = &g_pool[v->handle];
    if (h->av >= 0) audio_stop(h->av);
    h->v = 0;
    h->av = -1;
    h->pending = 0;
    v->handle = -1;
}

static int voice_sounding(const Voice3 *v) {
    return v->handle >= 0 && g_pool[v->handle].av >= 0 && audio_active(g_pool[v->handle].av);
}

/* A place for a request of priority prio at d metres with this gain: a free one, else that of the voice whose score
   gain x 2^prio / d^2 is the lowest, when it is under the request's own; -1 when every voice in place scores more. */
static int pool_take(int prio, float d, float gain) {
    float best = (float)(1 << (prio < 0 ? 0 : prio)) * gain, best_d2 = d * d;
    int pick = -1, i;
    for (i = 0; i < g_pool_n; i++) {
        Handle *h = &g_pool[i];
        float s, d2;
        if (!h->v) return i;
        if (!h->v->loop && !h->pending && (h->av < 0 || !audio_active(h->av))) {
            h->v->handle = -1;
            h->v = 0;
            h->av = -1;
            return i;
        }
        s = h->v->gain * h->v->vol * (float)(1 << (h->prio < 0 ? 0 : h->prio));
        d2 = h->dist * h->dist;
        if (s * best_d2 < best * d2) {
            pick = i;
            best = s;
            best_d2 = d2;
        }
    }
    if (pick >= 0) voice_stop(g_pool[pick].v);
    return pick;
}

/* The voice's levels, pan and pitch from its last request and the listener; a loop already sounding is moved (with
   the Doppler shift), anything else starts, a sample without loop from its beginning. */
static void voice_apply(Handle *h) {
    Voice3 *v = h->v;
    float d[3], u[3] = {0, 0, 0}, dist, gain, pan = 0, pitch = v->pitch;
    int k, sounding = v->loop && h->av >= 0 && audio_active(h->av);
    for (k = 0; k < 3; k++) d[k] = v->pos[k] - g_ear.pos[k];
    dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (v->flags & VF_FLAT) {
        gain = v->gain * v->vol;
    } else {
        float x = v->k * dist + v->b;
        gain = v->gain * v->vol;
        if (x >= 1.0f) gain *= (1.0f - v->shape) / x + v->shape / (x * x * x);
    }
    /* The camera's ListenerVol multiplies every voice's level (sub_547DB0 reads the sound object's +0xA4, which the
       camera manager sets each frame: spec_son 13.6). */
    gain *= g_ear.vol;
    if (gain > 1.0f) gain = 1.0f;
    h->gain = gain;
    if (dist > 0) {
        for (k = 0; k < 3; k++) u[k] = d[k] / dist;
    }
    if (sounding && !(v->flags & VF_NO_DOPPLER)) {
        float c = settings_value("Speed Of Sound", 300.0f), rel, den;
        if (c < 1.0f) c = 1.0f;
        rel = ((v->vel[0] - g_ear.vel[0]) * u[0] + (v->vel[1] - g_ear.vel[1]) * u[1] + (v->vel[2] - g_ear.vel[2]) * u[2]) / c;
        den = rel + 1.0f < 0.001f ? 0.001f : rel + 1.0f;
        pitch *= sqrtf(fmaxf(1.0f - rel, 0.0f) / den);
    }
    pitch = clampf(pitch, 1.0f / 64.0f, 64.0f);
    if (!((v->flags & VF_CENTRE) && (v->flags & VF_FLAT))) pan = g_ear.right[0] * u[0] + g_ear.right[1] * u[1] + g_ear.right[2] * u[2];
    h->pan = pan;
    if (sounding) {
        audio_set(h->av, gain, pan, pitch);
        return;
    }
    if (h->av >= 0) audio_stop(h->av);
    h->av = audio_play(v->s, AUDIO_BUS_FX, gain, pan, pitch, v->loop);
    if (h->av >= 0 && (v->flags & VF_RANDOM_START)) audio_seek(h->av, rnd());
}

/* A request (the game's voice call): under 1/512 the voice stops; else it keeps or takes a place of the pool and is
   applied at the frame's pass, or at once (now). */
static void voice_ask(Voice3 *v, int prio, const float pos[3], const float vel[3], float vol, float pitch, int now) {
    static const float zero[3] = {0, 0, 0};
    float d = 0;
    Handle *h;
    if (!v->s) return;
    if (vol < 1.0f / 512.0f) vol = 0;
    if (vol > 1.0f) vol = 1.0f;
    v->vol = vol;
    v->pitch = pitch;
    memcpy(v->pos, pos ? pos : zero, sizeof(v->pos));
    memcpy(v->vel, vel ? vel : zero, sizeof(v->vel));
    if (vol <= 0) {
        voice_stop(v);
        return;
    }
    if (!(v->flags & VF_FLAT)) {
        float a = v->pos[0] - g_ear.pos[0], b = v->pos[1] - g_ear.pos[1], c = v->pos[2] - g_ear.pos[2];
        d = sqrtf(a * a + b * b + c * c);
    }
    if (v->handle < 0) {
        int k = pool_take(prio, d, v->gain * v->vol);
        if (k < 0) return;
        v->handle = (short)k;
        g_pool[k].v = v;
        g_pool[k].av = -1;
    }
    h = &g_pool[v->handle];
    h->prio = prio;
    h->dist = d;
    h->pending = 1;
    if (now) {
        voice_apply(h);
        h->pending = 0;
    }
}

/* Once a frame, after the requests: the loops and the voices asked are applied; a sample that played out gives its
   place back. */
static void voices_frame(void) {
    int i;
    for (i = 0; i < POOL_MAX; i++) {
        Handle *h = &g_pool[i];
        if (!h->v) continue;
        if (h->v->loop || h->pending) {
            voice_apply(h);
            h->pending = 0;
        } else if (h->av < 0 || !audio_active(h->av)) {
            h->v->handle = -1;
            h->v = 0;
            h->av = -1;
        }
    }
}

static void voices_reset(void) {
    int i;
    for (i = 0; i < POOL_MAX; i++) {
        if (g_pool[i].v) voice_stop(g_pool[i].v);
        g_pool[i].av = -1;
    }
}

static int voices_used(void) {
    int i, n = 0;
    for (i = 0; i < POOL_MAX; i++) n += g_pool[i].v != 0;
    return n;
}

/* ---- vehicles (spec_son 1, 2) ---- */

static int vs_loops(int id) {
    return id <= 23 || (id >= 33 && id <= 39) || id == VS_STARTING || id >= VS_FIRE;
}

static int vs_group(int id) {
    if (id < VS_TRANNY || id == VS_HORN) return GRP_ENGINE;
    if (id < VS_WIND || (id >= VS_SHIFT_UP && id < VS_SCRUB) || (id >= VS_STARTING && id <= VS_LAUNCH) || id == VS_TC) return GRP_SHIFT;
    return GRP_OTHER;
}

/* The track TDF's own sounds (spec_circuits 3.5): InsideColl / OutsideColl (the hit sound 51) and InsideRoad /
   OutsideRoad (the rolling sound 23); "" none. */
static char g_tdf_coll[2][48], g_tdf_road[2][48];

/* A sample's name as the game opens it (sub_548C70 as a landmark): ".wav" added to a name that does not end with it. */
static void wav_name(const char *rel, char *name, size_t cap) {
    size_t n;
    str_copy(name, cap - 4, rel);
    n = strlen(name);
    if (n < 4 || strcasecmp(name + n - 4, ".wav") != 0) strcat(name, ".wav");
}

/* A sample of a vehicle as the game finds it (sub_548C70): the name as it is from the game's folder, then from the
   sound folders (SOUND_SURVEY_GAME). The .sfx's own folder and the vehicle's folders are the port's (files the game
   would not find: SOUND_SURVEY_PORT). SOUND_SURVEY_MISSING: none. */
static int car_find(const char *name, const char *sfx_dir, const char *veh_dir, char *path, size_t cap) {
    if (resolve_from(g_root, name, path, cap) || resolve_from(g_vehicle_dir, name, path, cap) || resolve_from(g_sound_dir, name, path, cap))
        return SOUND_SURVEY_GAME;
    if ((sfx_dir && sfx_dir[0] && resolve_from(sfx_dir, name, path, cap)) || (veh_dir && veh_dir[0] && walk_find(veh_dir, name, path, cap)))
        return SOUND_SURVEY_PORT;
    return SOUND_SURVEY_MISSING;
}

static AudioSample *car_file(const char *rel, const char *sfx_dir, const char *veh_dir) {
    char name[SFX_PATH + 8], path[PATH_CAP];
    AudioSample *s = 0;
    int i;
    if (!rel || !rel[0]) return 0;
    wav_name(rel, name, sizeof(name));
    for (i = 0; i < g_memo_count; i++) {
        if (strcasecmp(g_memo[i].rel, name) == 0) return g_memo[i].s;
    }
    if (car_find(name, sfx_dir, veh_dir, path, sizeof(path)) != SOUND_SURVEY_MISSING) {
        s = audio_sample(path, AUDIO_GROUP_CAR | (port_on(PORT_MONO_SOUNDS) ? AUDIO_MONO : 0));
    }
    if (g_memo_count == g_memo_cap) {
        int cap = g_memo_cap ? 2 * g_memo_cap : 128;
        Memo *m = realloc(g_memo, (size_t)cap * sizeof(*m));
        if (!m) return s;
        g_memo = m;
        g_memo_cap = cap;
    }
    str_copy(g_memo[g_memo_count].rel, SFX_PATH, name);
    g_memo[g_memo_count++].s = s;
    return s;
}

/* The .sfx's sample of each sound number. */
static void bank_names(const SfxView *v, const SfxSample *out[VS_SOUNDS]) {
    int i;
    for (i = 0; i < VS_SOUNDS; i++) out[i] = 0;
    for (i = 0; i < SFX_ENGINE_MAX; i++) {
        out[VS_COAST + i] = &v->engine[SFX_COAST][i];
        out[VS_POWER + i] = &v->engine[SFX_POWER][i];
    }
    for (i = 0; i < 2; i++) {
        out[VS_TRANNY + i] = &v->tranny[SFX_COAST][i];
        out[VS_TRANNY + 2 + i] = &v->tranny[SFX_POWER][i];
    }
    out[VS_WIND] = &v->wind;
    out[VS_BRAKE_LO] = &v->brakes_low;
    out[VS_BRAKE_HI] = &v->brakes_high;
    for (i = 0; i < SFX_SURFACES; i++) out[VS_ROAD + i] = &v->road[i];
    for (i = 0; i < SFX_SHIFTS; i++) {
        out[VS_SHIFT_UP + i] = &v->shift_up[i];
        out[VS_SHIFT_DOWN + i] = &v->shift_down[i];
        out[VS_BACKFIRE + i] = &v->backfire[i];
    }
    out[VS_SCRUB] = &v->scrub;
    for (i = 0; i < 5; i++) out[VS_SKID + i] = &v->skid[i];
    out[VS_SCRAPE] = &v->scraping;
    for (i = 0; i < SFX_VARIANTS; i++) {
        out[VS_HIT_WALL + i] = &v->hit_wall[i];
        out[VS_HIT_CAR + i] = &v->hit_car[i];
    }
    out[VS_HIT_CONE] = &v->hit_cone;
    out[VS_STARTING] = &v->starting;
    out[VS_STARTER] = &v->starter;
    out[VS_LIMITER] = &v->limiter;
    out[VS_LAUNCH] = &v->launch;
    out[VS_FIRE] = &v->fire;
    out[VS_HORN] = &v->horn;
    out[VS_TC] = &v->traction;
    out[VS_MIRROR] = &v->mirror;
    out[VS_SEAT] = &v->seat;
}

static void vs_label(int i, char *out, size_t cap);
static int g_slog_every;

/* One view's samples of a bank. A sound that neither default.sfx, nor the car's .sfx, nor its upgrade levels' SFX= lines
   name does not exist (the game has no file of its own to fall back on, spec_son 1); the track's own files give 23 and
   51. With "soundlog", each sample named and whether it was read go to log.txt. */
static void bank_view(Bank *b, int view) {
    const SfxSample *names[VS_SOUNDS];
    int l, i;
    if (b->have[view]) return;
    b->have[view] = 1;
    bank_names(&b->sfx.view[view], names);
    for (i = 0; i < VS_SOUNDS; i++) {
        b->snd[view][i].s = names[i] ? car_file(names[i]->path, b->sfx_dir, b->veh_dir) : 0;
        b->snd[view][i].gain = names[i] ? names[i]->gain : 1.0f;
        if (g_slog_every > 0 && names[i] && names[i]->path[0]) {
            char label[48], line[PATH_CAP + 200];
            vs_label(i, label, sizeof(label));
            snprintf(line, sizeof(line), "sound: %s %s %s: %s x%.2f %s", b->key[0] ? b->key : "default.sfx", view == SFX_IN ? "in" : "out", label,
                     names[i]->path, (double)names[i]->gain, b->snd[view][i].s ? "read" : "NOT READ");
            glview_log(line);
        }
    }
    b->snd[view][VS_ROAD_OWN].s = car_file(g_tdf_road[view == SFX_IN ? 0 : 1], 0, 0);
    b->snd[view][VS_HIT_OWN].s = car_file(g_tdf_coll[view == SFX_IN ? 0 : 1], 0, 0);
    for (l = 0; l < 2; l++) {
        /* A layer counts while the .sfx names its sample (sub_5AF900 makes the slot's entry for any name, sub_5AF2C0
           counts the entries): a sample that cannot be read is a silent layer, the next ones still sound. */
        const SfxSample *const *e = &names[l == SFX_COAST ? VS_COAST : VS_POWER];
        b->layers[view][l] = 0;
        while (b->layers[view][l] < b->sfx.view[view].engine_count[l] && e[b->layers[view][l]] && e[b->layers[view][l]]->path[0]) b->layers[view][l]++;
    }
}

static int veh_sounds(const char *veh_path, char *out, size_t cap);
static int car_sfx(const char *veh_path, char *out, size_t cap);

/* A sound number's name for the survey's lines. */
static void vs_label(int i, char *out, size_t cap) {
    static const struct { int at, n; const char *name; } k[] = {
        {VS_COAST, 5, "engine coast"}, {VS_POWER, 5, "engine power"}, {VS_TRANNY, 4, "gearbox"}, {VS_WIND, 1, "wind"},
        {VS_BRAKE_LO, 1, "brakes low"}, {VS_BRAKE_HI, 1, "brakes high"}, {VS_ROAD, 6, "road"}, {VS_SHIFT_UP, 3, "shift up"},
        {VS_SHIFT_DOWN, 3, "shift down"}, {VS_BACKFIRE, 3, "backfire"}, {VS_SCRUB, 1, "scrub"}, {VS_SKID, 5, "skid"},
        {VS_SCRAPE, 1, "scraping"}, {VS_HIT_WALL, 5, "hit wall"}, {VS_HIT_CAR, 5, "hit car"}, {VS_HIT_CONE, 1, "hit cone"},
        {VS_STARTING, 1, "starting"}, {VS_STARTER, 1, "starter"}, {VS_LIMITER, 1, "limiter"}, {VS_LAUNCH, 1, "launch"},
        {VS_FIRE, 1, "fire"}, {VS_HORN, 1, "horn"}, {VS_TC, 1, "traction control"}, {VS_MIRROR, 1, "mirror"}, {VS_SEAT, 1, "seat"}};
    size_t j;
    for (j = 0; j < sizeof(k) / sizeof(k[0]); j++) {
        if (i >= k[j].at && i < k[j].at + k[j].n) {
            if (k[j].n > 1) snprintf(out, cap, "%s %d", k[j].name, i - k[j].at + 1);
            else snprintf(out, cap, "%s", k[j].name);
            return;
        }
    }
    snprintf(out, cap, "sound %d", i);
}

/* Where a vehicle's sounds are read from (sub_5B2460): the defaults (default.sfx), the car's .sfx found from the VEH's
   folder; the .sfx's and the VEH's folders for the port's own sample search. */
typedef struct BankSrc {
    char sfx_path[PATH_CAP];  /* the car's .sfx, "" none */
    char sfx_dir[PATH_CAP], veh_dir[PATH_CAP];
    char base_path[PATH_CAP]; /* the default.sfx read, "" none */
    char *text;               /* the .sfx and the SFX= lines (phys_sfx_text, malloc'd), 0 none */
    size_t sfx_len;           /* the .sfx's part of text */
    int up_lines;             /* the SFX= lines of its upgrade levels */
    char up_note[200];        /* their types and levels */
} BankSrc;

/* default.sfx, read when none is yet (d->have): <VehiclesDir>default.sfx. Its first reading sets the distance groups,
   as the game's reader writes its globals. */
static void dflt_read(Dflt *d, SfxAtten atten[GRPS]) {
    char vdir[PATH_CAP], path[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0;
    if (d->have) return;
    if (vref_vehicles_dir()[0]) str_copy(vdir, sizeof(vdir), vref_vehicles_dir());
    else config_dir(0, "VehiclesDir", "GameData\\Vehicles", vdir, sizeof(vdir));
    if (!find_ci(vdir, "default.sfx", path, sizeof(path)) || !read_file(path, &text, &size)) return;
    sfx_defaults(&d->sfx);
    sfx_parse(&d->sfx, (const char *)text);
    free(text);
    d->have = 1;
    str_copy(d->path, sizeof(d->path), path);
    atten[GRP_ENGINE] = d->sfx.engine_atten;
    atten[GRP_SHIFT] = d->sfx.shift_atten;
    atten[GRP_OTHER] = d->sfx.other_atten;
}

/* A vehicle's .sfx as its load reads it (sub_5B2460): default.sfx's tables (d), then, as one file, the car's .sfx and the
   SFX= lines of its upgrade levels (phys_sfx_text; ai: an AI car's levels) over them; base (when given) receives the
   defaults alone, mid the defaults and the car's .sfx alone, for the survey's origins. atten: the game's three distance
   groups (its globals, or the survey's copies): a file that leaves them out keeps those of the file read before it. 0
   when nothing can be read (no default.sfx, no .sfx, no line); src->text is the caller's to free. */
static int bank_read(const char *veh_path, int ai, SfxAtten atten[GRPS], Dflt *d, Sfx *out, Sfx *base, Sfx *mid, BankSrc *src) {
    int have_car, g;
    memset(src, 0, sizeof(*src));
    parent_of(veh_path, src->veh_dir, sizeof(src->veh_dir));
    have_car = car_sfx(veh_path, src->sfx_path, sizeof(src->sfx_path));
    if (!have_car) src->sfx_path[0] = 0;
    else parent_of(src->sfx_path, src->sfx_dir, sizeof(src->sfx_dir));
    src->text = phys_sfx_text(veh_path, ai, src->sfx_path, &src->sfx_len, &src->up_lines, src->up_note, sizeof(src->up_note));
    dflt_read(d, atten);
    if (d->have) {
        *out = d->sfx;
        str_copy(src->base_path, sizeof(src->base_path), d->path);
    } else {
        sfx_defaults(out);
    }
    out->engine_atten = atten[GRP_ENGINE];
    out->shift_atten = atten[GRP_SHIFT];
    out->other_atten = atten[GRP_OTHER];
    if (base) *base = *out;
    if (!src->text) {
        if (mid) *mid = *out;
        return d->have;
    }
    /* Each file the reader reads starts from the game's own engine mix. */
    for (g = 0; g < 2; g++) {
        out->engine_min[g] = 0.35f;
        out->engine_throttle[g] = 0.40f;
        out->engine_rev[g] = 0.25f;
    }
    if (mid) {
        char keep = src->text[src->sfx_len];
        *mid = *out;
        src->text[src->sfx_len] = 0;
        sfx_parse(mid, src->text);
        src->text[src->sfx_len] = keep;
    }
    sfx_parse(out, src->text);
    atten[GRP_ENGINE] = out->engine_atten;
    atten[GRP_SHIFT] = out->shift_atten;
    atten[GRP_OTHER] = out->other_atten;
    return 1;
}

/* The survey's lookups, kept for the run: a file's audio_probe answer by its path (many cars share their samples). */
typedef struct SvProbe {
    char *path;
    char *why; /* 0 taken */
} SvProbe;
static SvProbe *g_svp;
static int g_svp_n, g_svp_cap;

static unsigned sv_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned)(unsigned char)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s)) * 16777619u;
    return h;
}

static const char *sv_probe(const char *path) {
    char why[96];
    unsigned h;
    int i, ok;
    if (g_svp_n * 2 >= g_svp_cap) {
        SvProbe *old = g_svp;
        int cap = g_svp_cap ? 2 * g_svp_cap : 4096, oc = g_svp_cap;
        SvProbe *nt = calloc((size_t)cap, sizeof(*nt));
        if (!nt) return audio_probe(path, why, sizeof(why)) ? 0 : "refused";
        for (i = 0; i < oc; i++) {
            if (old[i].path) {
                unsigned k = sv_hash(old[i].path) & (unsigned)(cap - 1);
                while (nt[k].path) k = (k + 1) & (unsigned)(cap - 1);
                nt[k] = old[i];
            }
        }
        free(old);
        g_svp = nt;
        g_svp_cap = cap;
    }
    h = sv_hash(path) & (unsigned)(g_svp_cap - 1);
    while (g_svp[h].path) {
        if (strcasecmp(g_svp[h].path, path) == 0) return g_svp[h].why;
        h = (h + 1) & (unsigned)(g_svp_cap - 1);
    }
    ok = audio_probe(path, why, sizeof(why));
    g_svp[h].path = xstrdup(path);
    g_svp[h].why = ok ? 0 : xstrdup(why);
    g_svp_n++;
    return g_svp[h].why;
}

void sound_survey(const char *root, const char *veh_path, int ai, SoundSurveyNote fn, void *ctx) {
    char root_was[PATH_CAP], vdir_was[PATH_CAP], sdir_was[PATH_CAP], value[160] = "";
    const SfxSample *names[VS_SOUNDS], *nbase[VS_SOUNDS], *nmid[VS_SOUNDS];
    SfxAtten atten[GRPS];
    SoundSurveyItem it;
    uint8_t *text = 0;
    size_t size = 0;
    BankSrc src;
    Sfx *sfx;
    Dflt *d;
    int view, i;
    if (!fn || !veh_path || !veh_path[0] || !(sfx = calloc(3, sizeof(Sfx)))) return;
    /* A run started in this series: default.sfx as its VehiclesDir gives it, none read before. */
    if (!(d = calloc(1, sizeof(Dflt)))) {
        free(sfx);
        return;
    }
    /* The folders of the series in use (sound_config_changed's), kept for the run as they were. */
    str_copy(root_was, sizeof(root_was), g_root);
    str_copy(vdir_was, sizeof(vdir_was), g_vehicle_dir);
    str_copy(sdir_was, sizeof(sdir_was), g_sound_dir);
    str_copy(g_root, sizeof(g_root), root);
    config_dir(0, "SoundDir", "GameData\\Sounds", g_sound_dir, sizeof(g_sound_dir));
    config_dir(0, "VehicleSound", "GameData\\Sounds", g_vehicle_dir, sizeof(g_vehicle_dir));
    memcpy(atten, g_atten, sizeof(atten));
    memset(&it, 0, sizeof(it));
    veh_sounds(veh_path, value, sizeof(value));
    if (!bank_read(veh_path, ai, atten, d, &sfx[0], &sfx[1], &sfx[2], &src)) {
        sfx_defaults(&sfx[0]);
        sfx[1] = sfx[2] = sfx[0];
    }
    free(src.text);
    it.kind = SOUND_SURVEY_BANK;
    it.name = value;
    it.where = src.sfx_path[0] ? src.sfx_path : 0;
    fn(ctx, &it);
    it.kind = SOUND_SURVEY_DEFAULTS;
    it.name = "default.sfx";
    it.where = src.base_path[0] ? src.base_path : 0;
    fn(ctx, &it);
    if (src.up_lines) {
        char lines[32];
        snprintf(lines, sizeof(lines), "%d", src.up_lines);
        it.kind = SOUND_SURVEY_UPGRADES;
        it.name = lines;
        it.where = 0;
        it.why = src.up_note;
        fn(ctx, &it);
        it.why = 0;
    }
    if (src.sfx_path[0] && read_file(src.sfx_path, &text, &size)) {
        /* A sample's name the port keeps in SFX_PATH bytes: a longer one is cut (told, to be read in the game). */
        const char *p = (const char *)text;
        while (p && *p) {
            const char *e = strchr(p, '\n'), *eq = strchr(p, '=');
            size_t len = e ? (size_t)(e - p) : strlen(p);
            if (eq && eq < p + len) {
                const char *v = eq + 1, *end = p + len;
                char key[64], val[256];
                size_t kn = (size_t)(eq - p), vn;
                const char *c;
                const char *k0 = p;
                /* a sample's line only (VS_...), its comment off */
                while (k0 < eq && (*k0 == ' ' || *k0 == '\t')) k0++;
                for (c = v; c + 1 < end; c++) {
                    if (c[0] == '/' && c[1] == '/') {
                        end = c;
                        break;
                    }
                }
                while (v < end && (*v == ' ' || *v == '\t')) v++;
                while (end > v && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) end--;
                vn = (size_t)(end - v);
                if (strncasecmp(k0, "VS_", 3) == 0 && vn >= SFX_PATH && kn < sizeof(key) && (memchr(v, '.', vn) != 0)) {
                    memcpy(key, p, kn);
                    key[kn] = 0;
                    str_copy(val, sizeof(val), v);
                    if (vn < sizeof(val)) val[vn] = 0;
                    it.kind = SOUND_SURVEY_LONG;
                    it.name = str_trim(key);
                    it.where = 0;
                    it.why = val;
                    fn(ctx, &it);
                    it.why = 0;
                }
            }
            p = e ? e + 1 : 0;
        }
        free(text);
    }
    for (view = 0; view < SFX_VIEWS; view++) {
        bank_names(&sfx[0].view[view], names);
        bank_names(&sfx[1].view[view], nbase);
        bank_names(&sfx[2].view[view], nmid);
        for (i = 0; i < VS_SOUNDS; i++) {
            char name[SFX_PATH + 8], path[PATH_CAP], slot[48];
            if (!names[i] || !names[i]->path[0]) continue;
            /* car_file's names and order */
            wav_name(names[i]->path, name, sizeof(name));
            snprintf(slot, sizeof(slot), "%s ", view == SFX_IN ? "in" : "out");
            vs_label(i, slot + strlen(slot), sizeof(slot) - strlen(slot));
            it.kind = car_find(name, src.sfx_dir, src.veh_dir, path, sizeof(path));
            it.slot = slot;
            it.name = name;
            it.gain = names[i]->gain;
            /* Where the sample's name comes from: the last step of the reading that changed it. */
            if (strcmp(names[i]->path, nmid[i]->path) != 0 || names[i]->gain != nmid[i]->gain) it.origin = "upgrade";
            else if (strcmp(nmid[i]->path, nbase[i]->path) != 0 || nmid[i]->gain != nbase[i]->gain) it.origin = "sfx";
            else it.origin = "default.sfx";
            it.where = it.kind == SOUND_SURVEY_MISSING ? 0 : path;
            it.why = it.where ? sv_probe(path) : 0;
            fn(ctx, &it);
        }
    }
    str_copy(g_root, sizeof(g_root), root_was);
    str_copy(g_vehicle_dir, sizeof(g_vehicle_dir), vdir_was);
    str_copy(g_sound_dir, sizeof(g_sound_dir), sdir_was);
    free(d);
    free(sfx);
}

static int veh_sounds(const char *veh_path, char *out, size_t cap) {
    uint8_t *text = 0;
    size_t size = 0;
    int ok;
    if (!read_file(veh_path, &text, &size)) return 0;
    ok = ini_value((const char *)text, "Sounds", out, cap);
    free(text);
    return ok;
}

/* The car's .sfx, found from the .veh's folder. */
static int car_sfx(const char *veh_path, char *out, size_t cap) {
    char veh_dir[PATH_CAP], sfx_name[96];
    if (!veh_path || !veh_path[0]) return 0;
    parent_of(veh_path, veh_dir, sizeof(veh_dir));
    return veh_sounds(veh_path, sfx_name, sizeof(sfx_name)) && walk_find(veh_dir, sfx_name, out, cap);
}

/* The bank of a vehicle: the one already read for its .sfx and upgrade lines, else a new one (bank_read): the defaults
   (default.sfx), then the car's file and its levels' SFX= lines over them. The engine's volume mix starts from the
   game's own values (0.35, 0.40, 0.25) in each file read; the three distance groups are the game's globals (g_atten).
   both: every view's samples are read at once; ai: an AI car's upgrade levels. */
static Bank *bank_get(const char *veh_path, int view, int both, int ai) {
    char sfx_path[PATH_CAP];
    BankSrc src;
    Bank *b;
    char *text;
    int i, have_car;
    have_car = car_sfx(veh_path, sfx_path, sizeof(sfx_path));
    if (!have_car) sfx_path[0] = 0;
    text = phys_sfx_text(veh_path, ai, sfx_path, 0, 0, 0, 0);
    for (i = 0; i < g_bank_count; i++) {
        if (strcasecmp(g_banks[i]->key, sfx_path) == 0 && strcmp(g_banks[i]->text ? g_banks[i]->text : "", text ? text : "") == 0) {
            free(text);
            b = g_banks[i];
            bank_view(b, view);
            if (both) bank_view(b, view == SFX_IN ? SFX_OUT : SFX_IN);
            return b;
        }
    }
    free(text);
    if (g_bank_count == g_bank_cap) {
        int cap = g_bank_cap ? 2 * g_bank_cap : 8;
        Bank **nb = realloc(g_banks, (size_t)cap * sizeof(*nb));
        if (!nb) return 0;
        g_banks = nb;
        g_bank_cap = cap;
    }
    b = calloc(1, sizeof(*b));
    if (!b) return 0;
    if (!bank_read(veh_path, ai, g_atten, &g_dflt, &b->sfx, 0, 0, &src)) {
        free(src.text);
        free(b);
        return 0;
    }
    b->text = src.text;
    if (src.up_lines) {
        char line[PATH_CAP + 300];
        snprintf(line, sizeof(line), "sound: %s: %d SFX= lines of its upgrade levels (%s)", src.sfx_path[0] ? src.sfx_path : veh_path, src.up_lines,
                 src.up_note);
        glview_log(line);
    }
    str_copy(b->key, sizeof(b->key), src.sfx_path);
    str_copy(b->veh_dir, sizeof(b->veh_dir), src.veh_dir);
    str_copy(b->sfx_dir, sizeof(b->sfx_dir), src.sfx_dir);
    b->atten[GRP_ENGINE] = g_atten[GRP_ENGINE];
    b->atten[GRP_SHIFT] = g_atten[GRP_SHIFT];
    b->atten[GRP_OTHER] = g_atten[GRP_OTHER];
    g_banks[g_bank_count++] = b;
    bank_view(b, view);
    if (both) bank_view(b, view == SFX_IN ? SFX_OUT : SFX_IN);
    return b;
}

/* log.txt: what a bank's load took and what it could not load (a refused sample is a silent sound). */
static void load_report(const char *what, const char *file) {
    unsigned ok, failed, kib;
    const char *name, *why;
    char line[PATH_CAP + 200];
    audio_load_stats(&ok, &failed, &kib, &name, &why);
    /* A vehicle that shares a bank already read has nothing to say. */
    if (!ok && !failed && strncmp(what, "opponent", 8) == 0) return;
    if (failed) {
        snprintf(line, sizeof(line), "sound: %s %s: %u samples loaded (%u KiB), %u NOT LOADED (the last: %s, %s)", what, file ? file : "",
                 ok, kib, failed, name, why);
    } else {
        snprintf(line, sizeof(line), "sound: %s %s: %u samples loaded (%u KiB), none refused", what, file ? file : "", ok, kib);
    }
    glview_log(line);
}

static Veh *veh_at(int car, int make) {
    if (car < 0) return 0;
    if (car >= g_veh_cap) {
        int cap = car + 8, i;
        Veh **nv;
        if (!make) return 0;
        nv = realloc(g_veh, (size_t)cap * sizeof(*nv));
        if (!nv) return 0;
        for (i = g_veh_cap; i < cap; i++) nv[i] = 0;
        g_veh = nv;
        g_veh_cap = cap;
    }
    if (!g_veh[car] && make) {
        int i;
        g_veh[car] = calloc(1, sizeof(Veh));
        if (g_veh[car]) {
            for (i = 0; i < VS_SOUNDS; i++) g_veh[car]->voice[i].handle = -1;
            g_veh[car]->view = SFX_OUT;
        }
    }
    return g_veh[car];
}

/* The voices of the vehicle's view: each sound's sample and gain, and its group's distance curve. Every request is
   forgotten and the loops of the view left stop (the game's change of view). */
static void veh_voices(Veh *v, int view) {
    int i;
    for (i = 0; i < VS_SOUNDS; i++) {
        const SfxAtten *a = &v->bank->atten[vs_group(i)];
        Voice3 *vc = &v->voice[i];
        if (vc->handle >= 0 && (vc->loop || vc->s != v->bank->snd[view][i].s)) voice_stop(vc);
        if (vc->handle < 0) voice_init(vc, v->bank->snd[view][i].s, v->bank->snd[view][i].gain, vs_loops(i), 0);
        voice_range(vc, a->range, a->shape, a->ambient);
        v->ask[i].on = 0;
        v->touched[i] = 1;
    }
    v->view = view;
}

static void veh_silence(Veh *v) {
    int i;
    for (i = 0; i < VS_SOUNDS; i++) {
        if (v->voice[i].loop) voice_stop(&v->voice[i]);
        v->ask[i].on = 0;
        v->touched[i] = 1;
    }
}

/* The opponents' banks the machine keeps (port, ~Opponent Sound Banks): past that many different .sfx (with their
   upgrade lines) besides the player's, a car takes the player's bank. 0: no limit (the game). */
static int bank_allowed(const char *veh_path) {
    int limit = (int)port_value(PORT_OPPONENT_SOUND_BANKS), i, ok = 0;
    char sfx[PATH_CAP], *text;
    if (limit <= 0 || g_bank_count <= limit) return 1;
    if (!car_sfx(veh_path, sfx, sizeof(sfx))) sfx[0] = 0;
    text = phys_sfx_text(veh_path, 1, sfx, 0, 0, 0, 0);
    for (i = 0; i < g_bank_count && !ok; i++) {
        ok = strcasecmp(g_banks[i]->key, sfx) == 0 && strcmp(g_banks[i]->text ? g_banks[i]->text : "", text ? text : "") == 0;
    }
    free(text);
    return ok;
}

/* A vehicle's sounds are read: its bank, the driver's volume ratio and the engine's priority, fixed here as the game
   fixes them when it reads the .sfx. */
static int veh_load(int car, const char *veh_path, int player) {
    Veh *v = veh_at(car, 1);
    int lazy = port_on(PORT_LAZY_INSIDE_SOUNDS), view;
    const char *from = veh_path;
    if (!v) return 0;
    if (v->loaded && strcmp(v->veh, veh_path) == 0) return 1;
    if (v->loaded) veh_silence(v);
    audio_load_stats(0, 0, 0, 0, 0);
    view = player ? SFX_IN : SFX_OUT;
    if (!player && g_veh_cap > 0 && g_veh[0] && g_veh[0]->loaded && !bank_allowed(veh_path)) from = g_veh[0]->veh;
    /* An AI car reads its AIUpgradeClass levels; one that takes the player's bank, the player's. */
    v->bank = bank_get(from, view, player || !lazy, !player && from == veh_path);
    str_copy(v->veh, sizeof(v->veh), veh_path);
    v->loaded = v->bank != 0;
    v->player = player;
    v->ratio = player ? settings_value("Player Volume Ratio", 1.0f) : settings_value("Other Volume Ratio", 0.7f);
    v->gear_known = 0;
    if (!v->bank) {
        load_report(player ? "car bank (not found)" : "opponent bank (not found)", veh_path);
        return 0;
    }
    veh_voices(v, SFX_OUT);
    load_report(player ? "car bank" : "opponent bank", v->bank->key[0] ? v->bank->key : "default.sfx");
    return 1;
}

/* A request of the frame (sub_5AFDA0 / sub_5AFE20 as landmarks): the volume times the driver's ratio, the priority
   one higher for the car on the player's physics, held to 3; pt: a point in the car's axes, or none. */
static void veh_ask(Veh *v, int id, int prio, float vol, float pitch, const float *pt) {
    Ask *a;
    if (!v || !v->loaded || id < 0 || id >= VS_SOUNDS) return;
    a = &v->ask[id];
    v->touched[id] = 1;
    if (v->type0) prio++;
    a->on = 1;
    a->prio = (signed char)(prio < 0 ? 0 : prio > 3 ? 3 : prio);
    a->vol = vol * v->ratio;
    a->pitch = pitch;
    a->has_pt = pt != 0;
    if (pt) memcpy(a->pt, pt, sizeof(a->pt));
}

static float veh_asked(const Veh *v, int id) {
    return v && v->ask[id].on ? v->ask[id].vol : 0.0f;
}

/* A layer's pitch at this engine speed: speed / NaturalRPM, 0 when NaturalRPM is 0 or less (the table keeps
   1 / natural, 0 then; sub_5AF110, sub_5AF270). */
static float layer_pitch(const SfxRpm *r, float rpm) {
    return r->natural > 0 ? rpm / r->natural : 0.0f;
}

/* One set of engine layers (coast or power) at this volume (sub_5AF330), as the game's table stands once the bank's
   samples are read (sub_5AF2C0, sub_5B2890): its layers are those the .sfx names a sample for, from the first on (a sample
   not read is a silent layer: 28 November 2026, SSTR's Saleen Raptor; before, the port stopped there); the last of them has
   no top (its MaximumRPM is replaced by FLT_MAX: past it the last sample goes on, higher and higher); each layer after
   the first keeps k = 1 / (the layer before's max - its own min), 0 when that is not positive. The first layer whose
   [min, max] holds the engine speed sounds; when the next one exists and the speed reaches its min, the two cross-fade,
   t = (speed - its min) x its k: this one at (1 - t), the next at t. Each at speed / natural. The other layers stop;
   under the first layer's min all of them do. Until 18 November 2026 the port kept the last layer's MaximumRPM: an
   engine past it went silent (the NSCRS' last layer ends at 8000 rpm, its limiter is at 9600: no engine from 8000 up). */
static void veh_layers(Veh *v, int l, float vol, int stop) {
    const SfxRpm *r = v->bank->sfx.view[v->view].rpm[l];
    Voice3 *vc = &v->voice[l == SFX_COAST ? VS_COAST : VS_POWER];
    int n = v->bank->layers[v->view][l], prio = v->player ? 3 : 2, i, j;
    float rpm = v->rpm;
    if (stop) {
        for (i = 0; i < SFX_ENGINE_MAX; i++) voice_stop(&vc[i]);
        return;
    }
    for (i = 0; i < n; i++) {
        if ((i == n - 1 || rpm <= r[i].max) && rpm >= r[i].min) break;
        voice_stop(&vc[i]);
    }
    if (i >= n) return;
    if (i + 1 == n || rpm < r[i + 1].min) {
        voice_ask(&vc[i], prio, v->pos, v->vel, vol, layer_pitch(&r[i], rpm), 0);
        j = i + 1;
    } else {
        float span = r[i].max - r[i + 1].min, t = (rpm - r[i + 1].min) * (span > 0 ? 1.0f / span : 0.0f);
        voice_ask(&vc[i], prio, v->pos, v->vel, (1.0f - t) * vol, layer_pitch(&r[i], rpm), 0);
        voice_ask(&vc[i + 1], prio, v->pos, v->vel, t * vol, layer_pitch(&r[i + 1], rpm), 0);
        j = i + 2;
    }
    for (; j < SFX_ENGINE_MAX; j++) voice_stop(&vc[j]);
}

/* The gearbox whine (sub_5B1EB0 as a landmark), when the output shaft turns: the power pair under a positive
   torque, the coast pair under a negative one; sound 1 under the blend range, sound 2 over it, cross-faded inside;
   each at min(1, |torque| / its torque) times the ramp shaft speed / TrannyInitialRampRPM, pitch shaft speed / its
   natural speed. */
static void veh_tranny(Veh *v) {
    const SfxView *sv = &v->bank->sfx.view[v->view];
    float w = fabsf(v->shaft_rpm), tq = v->torque, ramp, a, b;
    const SfxTranny *m;
    int base;
    if (w == 0) return;
    m = &sv->tranny_mix[tq >= 0 ? SFX_POWER : SFX_COAST];
    base = VS_TRANNY + (tq >= 0 ? 2 : 0);
    tq = fabsf(tq);
    ramp = clamp01(w / (v->bank->sfx.tranny_ramp_rpm > 1.0f ? v->bank->sfx.tranny_ramp_rpm : 1.0f));
    a = m->torque[0] > 0 ? fminf(tq / m->torque[0], 1.0f) : 1.0f;
    b = m->torque[1] > 0 ? fminf(tq / m->torque[1], 1.0f) : 1.0f;
    if (w < m->blend[0]) {
        veh_ask(v, base, 1, a * ramp, m->natural[0] > 0 ? w / m->natural[0] : 1.0f, 0);
    } else if (w > m->blend[1]) {
        veh_ask(v, base + 1, 1, b * ramp, m->natural[1] > 0 ? w / m->natural[1] : 1.0f, 0);
    } else {
        float span = m->blend[1] - m->blend[0], t = span > 0 ? (w - m->blend[0]) / span : 1.0f;
        veh_ask(v, base, 1, a * (1.0f - t) * ramp, m->natural[0] > 0 ? w / m->natural[0] : 1.0f, 0);
        veh_ask(v, base + 1, 1, t * b * ramp, m->natural[1] > 0 ? w / m->natural[1] : 1.0f, 0);
    }
}

/* Port tool ("prof engine:" in log.txt, PORTING "Engine sound on the console"): the player's engine as the sound took
   it at each of its updates since the last line: updates, engine speed (lowest, highest, mean and largest change from
   one update to the next), throttle changes, the engine's volume (lowest, highest). It tells an engine speed that swings
   (the simulation's) from a sound updated too seldom (the frame rate's). Read only, the sound's own figures. */
static struct {
    unsigned n, thr_flips;
    float rpm_lo, rpm_hi, rpm_sum, rpm_dmax, rpm_dsum, vol_lo, vol_hi, rpm_last, thr_last;
} g_eng;

void sound_prof_line(char *out, size_t cap) {
    float n = g_eng.n ? (float)g_eng.n : 1.0f;
    snprintf(out, cap,
             "prof engine: %u updates of the player's engine; rpm %.0f to %.0f (mean %.0f), change from one update to the next %.0f "
             "mean, %.0f most; throttle crossed 0.5 %u times; volume %.3f to %.3f",
             g_eng.n, g_eng.n ? g_eng.rpm_lo : 0.0f, g_eng.rpm_hi, g_eng.rpm_sum / n, g_eng.n > 1 ? g_eng.rpm_dsum / (n - 1.0f) : 0.0f,
             g_eng.rpm_dmax, g_eng.thr_flips, g_eng.n ? g_eng.vol_lo : 0.0f, g_eng.vol_hi);
    memset(&g_eng, 0, sizeof(g_eng));
}

static void eng_note(const Veh *v, float vol) {
    if (g_eng.n) {
        float d = fabsf(v->rpm - g_eng.rpm_last);
        g_eng.rpm_dsum += d;
        if (d > g_eng.rpm_dmax) g_eng.rpm_dmax = d;
        if ((v->throttle > 0.5f) != (g_eng.thr_last > 0.5f)) g_eng.thr_flips++;
        if (v->rpm < g_eng.rpm_lo) g_eng.rpm_lo = v->rpm;
        if (v->rpm > g_eng.rpm_hi) g_eng.rpm_hi = v->rpm;
        if (vol < g_eng.vol_lo) g_eng.vol_lo = vol;
        if (vol > g_eng.vol_hi) g_eng.vol_hi = vol;
    } else {
        g_eng.rpm_lo = g_eng.rpm_hi = v->rpm;
        g_eng.vol_lo = g_eng.vol_hi = vol;
    }
    g_eng.rpm_sum += v->rpm;
    g_eng.rpm_last = v->rpm;
    g_eng.thr_last = v->throttle;
    g_eng.n++;
}

/* A vehicle's frame (sub_5B2180 as a landmark): the engine's volume, its layers by load and speed, the gearbox; then
   each sound touched: asked, its voice gets the request (times SoundFX Volume; the traction control's times
   "Traction Control" and the engine's volume first); not asked, a loop stops. A car off the track is silent. */
static void veh_frame(Veh *v) {
    const Sfx *x;
    const SfxView *sv;
    float fx, rev, vol = 0, w0, w1, lo, hi;
    int np, i;
    if (!v || !v->loaded) return;
    if (!v->present) {
        if (v->was_present) veh_silence(v);
        v->was_present = 0;
        return;
    }
    v->was_present = 1;
    x = &v->bank->sfx;
    sv = &x->view[v->view];
    fx = settings_value("SoundFX Volume", 1.0f);
    np = v->player ? 0 : 1;
    w0 = 0.94f * v->idle_rpm;
    w1 = 1.02f * v->max_rpm;
    rev = w1 > w0 ? clamp01((v->rpm - w0) / (w1 - w0)) : 0.0f;
    if (v->rpm > 0) {
        vol = (x->engine_min[np] + v->throttle * x->engine_throttle[np] + rev * x->engine_rev[np]) * v->ratio *
              settings_value("Engine Volume", 1.0f);
        vol = clamp01(vol);
    }
    v->engine_vol = vol;
    if (v->player) eng_note(v, vol);
    lo = sv->load_blend[0];
    hi = sv->load_blend[1];
    if (v->throttle <= lo) {
        veh_layers(v, SFX_COAST, vol, 0);
        veh_layers(v, SFX_POWER, 0, 1);
    } else if (v->throttle < hi) {
        float t = (v->throttle - lo) / (hi - lo);
        veh_layers(v, SFX_COAST, (1.0f - t) * vol, 0);
        veh_layers(v, SFX_POWER, t * vol, 0);
    } else {
        veh_layers(v, SFX_COAST, 0, 1);
        veh_layers(v, SFX_POWER, vol, 0);
    }
    veh_tranny(v);
    v->shaft_rpm = 0;
    for (i = VS_TRANNY; i < VS_SOUNDS; i++) {
        Ask *a = &v->ask[i];
        if (!v->touched[i]) continue;
        if (a->on) {
            float pos[3], av = a->vol;
            if (i == VS_TC) av = clamp01(settings_value("Traction Control", 1.75f) * vol * av);
            memcpy(pos, v->pos, sizeof(pos));
            if (a->has_pt) {
                int k;
                for (k = 0; k < 3; k++) pos[k] += v->rot[k] * a->pt[0] + v->rot[3 + k] * a->pt[1] + v->rot[6 + k] * a->pt[2];
            }
            voice_ask(&v->voice[i], a->prio, pos, v->vel, av * fx, a->pitch, 0);
            a->on = 0;
        } else {
            if (v->voice[i].loop) voice_stop(&v->voice[i]);
            v->touched[i] = 0;
        }
    }
}

/* The view of the vehicle the camera rides in or looks at; the bank's samples of that view are read when missing. */
static void veh_view(Veh *v, int view) {
    if (!v || !v->loaded || v->view == view) return;
    if (!v->bank->have[view]) {
        audio_load_stats(0, 0, 0, 0, 0);
        bank_view(v->bank, view);
        load_report(view == SFX_IN ? "inside sounds" : "outside sounds", v->bank->key[0] ? v->bank->key : "default.sfx");
    }
    veh_voices(v, view);
}

/* The track's own files reach the banks already read (the player's is read before the track, race.c: the sounds
   first, while the heap is low) and their vehicles' voices. */
static void tdf_refresh(int id, char names[2][48]) {
    int b, view;
    for (b = 0; g_ready && b < g_bank_count; b++) {
        for (view = 0; view < SFX_VIEWS; view++) {
            if (g_banks[b]->have[view]) g_banks[b]->snd[view][id].s = car_file(names[view == SFX_IN ? 0 : 1], 0, 0);
        }
    }
    for (b = 0; g_ready && b < g_veh_cap; b++) {
        Veh *v = g_veh[b];
        if (v && v->loaded && v->voice[id].handle < 0) v->voice[id].s = v->bank->snd[v->view][id].s;
    }
}

void sound_tdf_coll(const char *inside, const char *outside) {
    str_copy(g_tdf_coll[0], sizeof(g_tdf_coll[0]), inside ? inside : "");
    str_copy(g_tdf_coll[1], sizeof(g_tdf_coll[1]), outside ? outside : "");
    tdf_refresh(VS_HIT_OWN, g_tdf_coll);
}

void sound_tdf_road(const char *inside, const char *outside) {
    str_copy(g_tdf_road[0], sizeof(g_tdf_road[0]), inside ? inside : "");
    str_copy(g_tdf_road[1], sizeof(g_tdf_road[1]), outside ? outside : "");
    tdf_refresh(VS_ROAD_OWN, g_tdf_road);
}

int sound_car_load(const char *veh_path) {
    if (!g_ready) return 0;
    sound_car_unload();
    g_pool_n = (int)settings_value("Maximum Effects", 16);
    if (g_pool_n < 1) g_pool_n = 1;
    if (g_pool_n > POOL_MAX) g_pool_n = POOL_MAX;
    g_ear.valid = 0;
    g_last_backfire = -10.0f;
    return veh_load(0, veh_path, 1);
}

int sound_other_load(int car, const char *veh_path) {
    if (!g_ready || car < 1 || !veh_path || !veh_path[0]) return 0;
    return veh_load(car, veh_path, 0);
}

int sound_other_loaded(int car, const char *veh_path) {
    const Veh *v = car >= 0 && car < g_veh_cap ? g_veh[car] : 0;
    return v && v->veh[0] && (!veh_path || strcmp(v->veh, veh_path) == 0);
}

void sound_car_unload(void) {
    int i;
    voices_reset();
    for (i = 0; i < g_veh_cap; i++) {
        free(g_veh[i]);
        g_veh[i] = 0;
    }
    for (i = 0; i < g_bank_count; i++) {
        free(g_banks[i]->text);
        free(g_banks[i]);
    }
    g_bank_count = 0;
    g_memo_count = 0;
    g_heard = -1;
    if (g_ready) audio_free_group(AUDIO_GROUP_CAR);
}

/* The car heard on the monitor is a vehicle like the others: nothing to prepare (kept for race.c). */
void sound_car_watch(const char *veh_path) {
    (void)veh_path;
}

void sound_car_mode(int mode) {
    int i;
    g_car_mode = mode;
    if (mode == SOUND_CAR_OFF) {
        for (i = 0; i < g_veh_cap; i++) {
            if (g_veh[i]) veh_silence(g_veh[i]);
        }
    }
}

/* Back to the monitor (sub_4BC7C0 -> sub_54A620, the sound system's method +16, sub_548820): every voice of the pool and
   every stream stopped at once (the spotter's and the pit's included; the music is not playing in a session). The
   vehicles' requests of the next frames sound again what they still ask. */
void sound_stop_all(void) {
    if (!g_ready) return;
    voices_reset();
    audio_stream_stop(AUDIO_STREAM_VOICE);
    spotter_stream_stopped();
    audio_stream_stop(AUDIO_STREAM_PIT);
    audio_stream_stop(AUDIO_STREAM_AMBIENT);
    g_wx_rain_on = 0;
}

void sound_pause_car(int paused) {
    audio_bus_pause(AUDIO_BUS_ENGINE, paused);
    audio_bus_pause(AUDIO_BUS_FX, paused);
    audio_bus_pause(AUDIO_BUS_AMBIENT, paused);
    audio_bus_pause(AUDIO_BUS_VOICE, paused);
    audio_stream_pause(AUDIO_STREAM_VOICE, paused);
    audio_stream_pause(AUDIO_STREAM_PIT, paused);
    audio_stream_pause(AUDIO_STREAM_AMBIENT, paused);
}

/* The track's dry sounds swapped for the wet ones (sound_set_wet). */
static int g_surf_wet;

void sound_set_wet(int wet) {
    g_surf_wet = wet != 0;
}

/* The scrub's bell over the grip fraction g (spec_son 3.3): nothing at or below -0.22 nor from 0.81, the top at 0.47. */
static float scrub_bell(float grip) {
    float phase;
    if (grip <= -0.22f || grip >= 0.81f) return 0.0f;
    phase = grip <= 0.47f ? (0.47f - grip) * 4.5530329f + 3.14159265f : (0.81f - grip) * 9.2399788f;
    return 0.5f * (1.0f - cosf(phase));
}

/* One tyre sound of the frame from its wheels' sums: the loudest wheel (held to 1), the pitch and the point as means
   weighted by the wheels' volumes; asked above 0.001 only (spec_son 3.2). */
typedef struct TyreSum {
    float top, sum, pitch, pt[3];
} TyreSum;

static void tyre_add(TyreSum *t, float v, float pitch, const float pt[3]) {
    if (v > t->top) t->top = v;
    if (!(v > 0)) return;
    t->sum += v;
    t->pitch += pitch * v;
    t->pt[0] += pt[0] * v;
    t->pt[1] += pt[1] * v;
    t->pt[2] += pt[2] * v;
}

static void tyre_ask(Veh *v, int id, int prio, const TyreSum *t) {
    float pt[3];
    if (!(t->top > 0.001f) || !(t->sum > 0)) return;
    pt[0] = t->pt[0] / t->sum;
    pt[1] = t->pt[1] / t->sum;
    pt[2] = t->pt[2] / t->sum;
    veh_ask(v, id, prio, t->top > 1.0f ? 1.0f : t->top, t->pitch / t->sum, pt);
}

/* The tyre sounds of the car watched (spec_son 3; sub_5A0430, sub_59FAD0, sub_59FCA0, sub_5A00F0 as landmarks), from
   what each wheel holds at the car's 40 Hz tick: the grip fraction g, the peak force Fmax, the contact's sliding speed
   and the rolling and skid sounds of the TDF block under it. With the "Vehicle Skidding / Scrubbing / Roadnoise"
   values of the player file.
   - Skid, per skid sound under the wheels: a wheel on that sound whose g is under the threshold (0.83 for the car on
     the player's physics, 0.5 for any other) gives (threshold - g) Fmax VolMult, and the pitch speed x FreqSpeed +
     g x FreqGrip + 1.05.
   - Scrub (sound 33), only for the car on the player's physics and only when a wheel is on the dry skid sound 34: a
     wheel on 34 gives bell(g) Fmax VolMult, the same pitch form with its own values.
   - Rolling, per rolling sound under the wheels, after the skids (the same number asked twice keeps the rolling):
     min(car speed, VolSpeed) Fmax VolMult, pitch car speed x FreqMult + FreqMin.
   Over w_on 0.03 the track's dry rolling and skid sounds (17, 34) are its wet ones (18, 35) on every block
   (spec_meteo 5.1): no wheel is on 34 then, so no scrub. */
static void car_tyres(Veh *v, const SoundCarState *s) {
    float speed = fabsf(s->speed);
    float sc_vol = settings_value("Vehicle Scrubbing VolMult", 0.00006103515625f);
    float sc_grip = settings_value("Vehicle Scrubbing FreqGrip", -0.25f);
    float sc_speed = settings_value("Vehicle Scrubbing FreqSpeed", 0.001953125f);
    float sk_vol = settings_value("Vehicle Skidding VolMult", 0.0001220703125f);
    float sk_grip = settings_value("Vehicle Skidding FreqGrip", -0.25f);
    float sk_speed = settings_value("Vehicle Skidding FreqSpeed", 0.001953125f);
    float rn_cap = settings_value("Vehicle Roadnoise VolSpeed", 32.0f);
    float rn_vol = settings_value("Vehicle Roadnoise VolMult", 0.000005f);
    float rn_min = settings_value("Vehicle Roadnoise FreqMin", 0.8f);
    float rn_mult = settings_value("Vehicle Roadnoise FreqMult", 0.00390625f);
    float thr = s->full_physics ? 0.83f : 0.5f;
    int roll[4], skid[4], rolls[4], skids[4], nr = 0, ns = 0, w, k;
    if (!s->have_grip) return;
    for (w = 0; w < 4; w++) {
        roll[w] = s->roll_id[w];
        skid[w] = s->skid_id[w];
        if (g_surf_wet) {
            if (roll[w] == 17) roll[w] = 18;
            if (skid[w] == 34) skid[w] = 35;
        }
        if (skid[w] > 0 && skid[w] < VS_SOUNDS) {
            for (k = 0; k < ns && skids[k] != skid[w]; k++) {
            }
            if (k == ns) skids[ns++] = skid[w];
        }
        if (roll[w] > 0 && roll[w] < VS_SOUNDS) {
            for (k = 0; k < nr && rolls[k] != roll[w]; k++) {
            }
            if (k == nr) rolls[nr++] = roll[w];
        }
    }
    for (k = 0; k < ns; k++) {
        TyreSum t;
        memset(&t, 0, sizeof(t));
        if (s->full_physics && skids[k] == VS_SKID) {
            TyreSum sc;
            memset(&sc, 0, sizeof(sc));
            for (w = 0; w < 4; w++) {
                if (skid[w] != VS_SKID) continue;
                tyre_add(&sc, scrub_bell(s->grip[w]) * s->fmax[w] * sc_vol, fabsf(s->slide_speed[w]) * sc_speed + sc_grip * s->grip[w] + 1.05f,
                         s->wheel_pt[w]);
            }
            tyre_ask(v, VS_SCRUB, 2, &sc);
        }
        for (w = 0; w < 4; w++) {
            if (skid[w] != skids[k] || !(thr > s->grip[w])) continue;
            tyre_add(&t, (thr - s->grip[w]) * s->fmax[w] * sk_vol, fabsf(s->slide_speed[w]) * sk_speed + sk_grip * s->grip[w] + 1.05f,
                     s->wheel_pt[w]);
        }
        tyre_ask(v, skids[k], 2, &t);
    }
    for (k = 0; k < nr; k++) {
        TyreSum t;
        memset(&t, 0, sizeof(t));
        for (w = 0; w < 4; w++) {
            float vol;
            if (roll[w] != rolls[k]) continue;
            vol = fminf(speed, rn_cap) * s->fmax[w] * rn_vol;
            if (vol > t.top) t.top = vol;
            t.sum += vol;
            t.pitch += (rn_mult * speed + rn_min) * vol;
            t.pt[0] += s->wheel_pt[w][0] * vol;
            t.pt[1] += s->wheel_pt[w][1] * vol;
            t.pt[2] += s->wheel_pt[w][2] * vol;
        }
        tyre_ask(v, rolls[k], 1, &t);
    }
}

/* A replayed car's tyres (spec_son 3.5, sub_59F260 as a landmark): per wheel on the ground, its block's skid sound at
   min(1, speed) x the hard-skid intensity of its recorded state, when above 0.01 and above what is already asked;
   its block's rolling sound at min(speed, 32) / 64, pitch speed / 256 + 0.8. */
static void car_tyres_replay(Veh *v, const SoundCarState *s) {
    float speed = fabsf(s->speed);
    int w;
    for (w = 0; w < 4; w++) {
        int roll = s->roll_id[w], skid = s->skid_id[w];
        float c = clamp01(s->rp_contact[w]), a, r;
        if (!(c > 0)) continue;
        if (g_surf_wet) {
            if (roll == 17) roll = 18;
            if (skid == 34) skid = 35;
        }
        a = fminf(speed, 1.0f) * s->rp_skid[w] * c;
        if (a > 0.01f && skid > 0 && skid < VS_SOUNDS && a > veh_asked(v, skid)) veh_ask(v, skid, 2, a, 1.0f, 0);
        r = c * fminf(speed, 32.0f) * 0.015625f;
        if (r > 0.01f && roll > 0 && roll < VS_SOUNDS && r > veh_asked(v, roll)) veh_ask(v, roll, 1, r, speed * 0.00390625f + 0.8f, 0);
    }
}

/* The wind (spec_son 5; sub_5A0430, for the car the camera follows only): a = |the air around the car - its velocity|,
   the air being the mean of the car's two wake samples (sub_45FA80 -> sub_595F60, every vehicle at the wakes' tick: 0
   out of every wake, a car's own wake never counts), both in the world; nothing under 2 m/s, then (u = (a - 2) / 98)
   u^2 held to 1, pitch a / 256 + 0.9, priority 1. In a car's wake the wind is that much weaker. Until 18 November 2026
   the port took the car's speed alone (the drafting left out). */
static void car_wind(Veh *v, const SoundCarState *s) {
    float d0 = s->air[0] - s->vel[0], d1 = s->air[1] - s->vel[1], d2 = s->air[2] - s->vel[2];
    float a = sqrtf(d0 * d0 + d1 * d1 + d2 * d2), u = (a - 2.0f) * 0.010204081f;
    if (u > 0) veh_ask(v, VS_WIND, 1, u <= 1.0f ? u * u : 1.0f, a * 0.00390625f + 0.89999998f, 0);
}

/* The brakes' hiss (spec_son 5; sub_5B1D70 as a landmark): the level atan(q / BrakePressure) 2 / pi, q the pedal
   times a quarter of the wheels' spins over the fastest one. That spin (the .sfx gives it as a speed at 0.3 m of
   radius) ramps the low sound in, cross-fades low into high and fades high out. A replayed car: 0.75 for the pedal. */
static void car_brakes(Veh *v, const SoundCarState *s) {
    const Sfx *x = &v->bank->sfx;
    float b = s->replayed ? (s->brake > 0 ? 0.75f : 0.0f) : s->brake;
    float sum = 0, top = 0, level, sp, ramp = x->brake_ramp_speed;
    int i;
    for (i = 0; i < 4; i++) {
        float w = fabsf(s->wheel_spin[i]);
        sum += w;
        if (w > top) top = w;
    }
    if (!(top > 0)) return;
    level = atanf(b * (sum / top) * 0.25f / x->brake_pressure) * TWO_OVER_PI;
    sp = top * 0.3f;
    if (sp < ramp) {
        veh_ask(v, VS_BRAKE_LO, 1, ramp > 0 ? level * sp / ramp : level, 1.0f, 0);
    } else if (sp < x->brake_blend[0]) {
        veh_ask(v, VS_BRAKE_LO, 1, level, 1.0f, 0);
    } else if (sp < x->brake_blend[1]) {
        float t = (sp - x->brake_blend[0]) / (x->brake_blend[1] - x->brake_blend[0]);
        veh_ask(v, VS_BRAKE_LO, 1, level * (1.0f - t), 1.0f, 0);
        veh_ask(v, VS_BRAKE_HI, 1, level * t, 1.0f, 0);
    } else if (sp < x->brake_fade[0]) {
        veh_ask(v, VS_BRAKE_HI, 1, level, 1.0f, 0);
    } else if (sp < x->brake_fade[1]) {
        veh_ask(v, VS_BRAKE_HI, 1, level * (1.0f - (sp - x->brake_fade[0]) / (x->brake_fade[1] - x->brake_fade[0])), 1.0f, 0);
    }
}

/* A hit (spec_collisions_joueur 11.2): volume (J - 1000) / 4000 held to 1, heard above 0.01 and above what the frame
   already asks; the wall and car sounds take one of their five samples by the volume, one higher half of the time. */
/* The vehicle sounds the game also records (class 2, sub-type 0: sub_5AFE80, sub_5AFFF0, sub_5A7BD0 write the number, the
   priority, the volume and the pitch they ask), handed to the replay's recorder: the vehicle (0 the player's car, 1 + i
   the AI car i) and what was asked before the driver's ratio. */
static void (*g_vask_hook)(int car, int id, int prio, float vol, float pitch);

void sound_set_vehicle_ask_hook(void (*hook)(int car, int id, int prio, float vol, float pitch)) {
    g_vask_hook = hook;
}

static void vask_note(const Veh *v, int id, int prio, float vol, float pitch) {
    int car;
    if (!g_vask_hook) return;
    for (car = 0; car < g_veh_cap; car++) {
        if (g_veh[car] == v) {
            g_vask_hook(car, id, prio, vol, pitch);
            return;
        }
    }
}

static void veh_hit(Veh *v, int kind, float impulse, const float *pt) {
    float vol = (impulse - 1000.0f) * 0.00025f;
    int level, id;
    if (vol <= 0.01f) return;
    if (vol > 1.0f) vol = 1.0f;
    level = (int)lrintf(vol * 3.0f);
    level = (level < 0 ? 0 : level > 3 ? 3 : level) + (rnd() < 0.5f ? 1 : 0);
    id = kind == SOUND_HIT_CAR ? VS_HIT_CAR + level : kind == SOUND_HIT_CONE ? VS_HIT_CONE : kind == SOUND_HIT_TIREWALL ? VS_HIT_OWN : VS_HIT_WALL + level;
    if (vol <= veh_asked(v, id)) return;
    veh_ask(v, id, 2, vol, 1.0f, pt);
    vask_note(v, id, 2, vol, 1.0f);
}

/* A gear change (spec_son 4.3): one of the three samples, at 0.7 f + 0.3 + 0.05 n (f the engine speed over its limit
   going up, the speed over the car's top speed going down) and the pitch (top-speed fraction - 0.25) / 2 + 1 + 0.05 n. */
static void veh_shift(Veh *v, int up, float rev_frac, float speed_frac) {
    float u = rnd(), f = up ? rev_frac : speed_frac;
    int pick = u < 1.0f / 3.0f ? 2 : u < 2.0f / 3.0f ? 1 : 0;
    float vol = clamp01(f) * 0.7f + 0.3f + rnd_signed() * 0.05f, pitch = (clamp01(speed_frac) - 0.25f) * 0.5f + 1.0f + rnd_signed() * 0.05f;
    veh_ask(v, (up ? VS_SHIFT_UP : VS_SHIFT_DOWN) + pick, 1, vol, pitch, 0);
    vask_note(v, (up ? VS_SHIFT_UP : VS_SHIFT_DOWN) + pick, 1, vol, pitch);
}

/* Test word "soundlog[=N]" (autotest.txt, main.c): every N frames of the field (30 without a number), one line: the
   car heard (view, speed, engine, each wheel's tyre inputs), the voices in use, then every vehicle that sounds with
   its sounds (number, volume asked after the ratios, pitch) and its distance to the listener. Kept here and written
   to log.txt by the main thread (sound_test_take), as the steps' lines are. Nothing without the word. */
static int g_slog_every;
static unsigned g_slog_count;
static char g_slog_buf[32768];
static size_t g_slog_len;
static char g_slog_head[512];

void sound_test_log(int every) {
    g_slog_every = every;
    g_slog_count = 0;
    g_slog_len = 0;
}

void sound_test_take(void (*emit)(const char *line)) {
    char *p = g_slog_buf, *nl;
    /* The spotter's lines (the script's errors, the game's trace; "spotlog"). */
    if (emit) spotter_take_log(emit);
    if (!g_slog_len || !emit) return;
    g_slog_buf[g_slog_len] = 0;
    while ((nl = strchr(p, '\n')) != 0) {
        *nl = 0;
        emit(p);
        p = nl + 1;
    }
    g_slog_len = 0;
}

static void slog_put(const char *line) {
    size_t n = strlen(line);
    if (g_slog_len + n + 2 > sizeof(g_slog_buf)) return;
    memcpy(g_slog_buf + g_slog_len, line, n);
    g_slog_len += n;
    g_slog_buf[g_slog_len++] = '\n';
}

static void slog_heard(const Veh *v, const SoundCarState *s) {
    size_t n;
    int i;
    if (g_slog_every <= 0) return;
    n = (size_t)snprintf(g_slog_head, sizeof(g_slog_head), "snd %.2f car %d %s v %.1f rpm %.0f thr %.2f", g_car_clock, s->car,
                         v->view == SFX_IN ? "in" : "out", s->speed, s->rpm, s->throttle);
    for (i = 0; i < 4 && s->have_grip && n < sizeof(g_slog_head) - 60; i++) {
        n += (size_t)snprintf(g_slog_head + n, sizeof(g_slog_head) - n, " | g %.3f F %.0f vc %.2f r%d s%d", s->grip[i], s->fmax[i],
                              s->slide_speed[i], s->roll_id[i], s->skid_id[i]);
    }
}

static void slog_frame(void) {
    char line[900];
    int c, i;
    if (g_slog_every <= 0 || ++g_slog_count % (unsigned)g_slog_every) return;
    if (g_slog_head[0]) slog_put(g_slog_head);
    g_slog_head[0] = 0;
    for (c = 0; c < g_veh_cap; c++) {
        const Veh *v = g_veh[c];
        size_t n;
        float dx, dy, dz;
        int any = 0;
        if (!v || !v->loaded || !v->present) continue;
        dx = v->pos[0] - g_ear.pos[0];
        dy = v->pos[1] - g_ear.pos[1];
        dz = v->pos[2] - g_ear.pos[2];
        /* Where the image shows it: the view's right is the renderer's, up x forward (track.c view_frame), the side
           its heading's right x the car's place from the eye (the game's axes: +x is a car's left). */
        n = (size_t)snprintf(line, sizeof(line), "snd  car %d at %.1f m %s eng %.3f:", c, sqrtf(dx * dx + dy * dy + dz * dz),
                             g_ear.fwd[2] * dx - g_ear.fwd[0] * dz >= 0 ? "image right" : "image left", v->engine_vol);
        for (i = 0; i < VS_SOUNDS && n < sizeof(line) - 60; i++) {
            const Voice3 *vc = &v->voice[i];
            if (vc->handle < 0 || !(vc->vol > 0)) continue;
            n += (size_t)snprintf(line + n, sizeof(line) - n, " s%d %.3f@%.3f g%.3f p%+.2f", i, vc->vol, vc->pitch, g_pool[vc->handle].gain,
                                  g_pool[vc->handle].pan);
            any = 1;
        }
        if (any) slog_put(line);
    }
    for (c = 0; c < g_emit_count; c++) {
        const Emitter *em = &g_emit[c];
        float dx = em->pos[0] - g_ear.pos[0], dy = em->pos[1] - g_ear.pos[1], dz = em->pos[2] - g_ear.pos[2];
        for (i = 0; i < 3; i++) {
            if (em->voice[i].handle < 0) continue;
            snprintf(line, sizeof(line), "snd  object %d (Special2 %d) at %.1f m: sample %d %.3f", c, em->type, sqrtf(dx * dx + dy * dy + dz * dz),
                     i + 1, em->voice[i].vol);
            slog_put(line);
        }
    }
    snprintf(line, sizeof(line), "snd  voices %d of %d, %d sounding objects, crowd level %.2f", voices_used(), g_pool_n, g_emit_count,
             g_crowd_level);
    slog_put(line);
}

static void veh_pose(Veh *v, const float pos[3], const float rot[9], const float vel[3]) {
    static const float ident[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memcpy(v->pos, pos, sizeof(v->pos));
    memcpy(v->rot, rot ? rot : ident, sizeof(v->rot));
    memcpy(v->vel, vel, sizeof(v->vel));
}

/* The car the camera follows: its engine and what only it sounds (tyres, wind, brakes), its events. */
void sound_car_update(const SoundCarState *s, float dt) {
    Veh *v;
    int monitor = g_car_mode == SOUND_CAR_MONITOR, i;
    float max_rpm;
    if (!g_ready || !s) return;
    if (dt > 0) g_car_clock += dt;
    v = veh_at(s->car, 0);
    g_heard = -1;
    if (!v || !v->loaded) return;
    if (g_car_mode == SOUND_CAR_OFF || (monitor && settings_value("Realtime In Monitor", 1) < 0.5f)) {
        v->present = 0;
        return;
    }
    g_heard = s->car;
    veh_view(v, s->inside ? SFX_IN : SFX_OUT);
    veh_pose(v, s->pos, s->rot, s->vel);
    if (s->inside) {
        /* The game shifts the source of the car the camera rides in to the camera's side of the car: nothing is panned. */
        float d[3], side;
        for (i = 0; i < 3; i++) d[i] = g_ear.pos[i] - v->pos[i];
        side = d[0] * v->rot[0] + d[1] * v->rot[1] + d[2] * v->rot[2];
        for (i = 0; i < 3; i++) v->pos[i] += v->rot[i] * side;
    }
    v->present = 1;
    v->type0 = s->full_physics;
    v->rpm = s->rpm;
    v->throttle = s->throttle;
    v->idle_rpm = s->idle_rpm;
    v->max_rpm = s->max_rpm;
    v->shaft_rpm = s->drive_rpm;
    v->torque = s->drive_torque;
    max_rpm = s->max_rpm > 0 ? s->max_rpm : 8000.0f;
    if (s->replayed) car_tyres_replay(v, s);
    else car_tyres(v, s);
    car_wind(v, s);
    car_brakes(v, s);
    if (s->shifted_up) veh_shift(v, 1, s->rpm / max_rpm, s->speed_frac);
    if (s->shifted_down) veh_shift(v, 0, s->rpm / max_rpm, s->speed_frac);
    v->gear = s->gear;
    v->gear_known = 1;
    /* The starter (spec_son 4.5): 52 loops while it cranks, 53 once when the engine catches. */
    if (s->starter) veh_ask(v, VS_STARTING, 2, 1.0f, 1.0f, 0);
    if (s->starting && veh_asked(v, VS_STARTER) == 0 && !voice_sounding(&v->voice[VS_STARTER])) veh_ask(v, VS_STARTER, 2, 1.0f, 1.0f, 0);
    /* The backfire event (spec_effets 7.2): the sound the event picked, VS_BACKFIRE_1..3, at volume 1 and pitch 1. */
    if (s->backfire >= 1 && s->backfire <= 3) {
        veh_ask(v, VS_BACKFIRE + s->backfire - 1, 2, 1.0f, 1.0f, 0);
        g_last_backfire = g_time;
    }
    if (s->impact > 0 || s->impact_impulse > 0) {
        veh_hit(v, s->impact_kind >= 0 && s->impact_kind < 4 ? s->impact_kind : SOUND_HIT_WALL,
                s->impact_impulse > 0 ? s->impact_impulse : 1000.0f * s->impact, s->impact_pt_set ? s->impact_pt : 0);
    }
    /* The body scraping of its last collision pass (sub_5B2180: sound 39, priority 1, at its point; spec_son 13). */
    if (s->scrape > 0) veh_ask(v, VS_SCRAPE, 1, clamp01(s->scrape), s->scrape_pitch, s->scrape_pt);
    if (s->horn) veh_ask(v, VS_HORN, 1, 1.0f, 1.0f, 0);
    if (s->fire > 0) veh_ask(v, VS_FIRE, 2, s->fire, 1.0f, 0);
    if (s->tc > 0) veh_ask(v, VS_TC, 1, fminf(4.0f * s->tc, 1.0f), 1.0f, 0);
    slog_heard(v, s);
}

/* Another car of the field (spec_son 0): its engine and gearbox, its gear changes, its backfires, its fire, its horn. */
void sound_other(int car, const SoundOther *o) {
    Veh *v = veh_at(car, 0);
    if (!g_ready || !v || !v->loaded || !o || car == g_heard) return;
    if (g_car_mode == SOUND_CAR_OFF || (g_car_mode == SOUND_CAR_MONITOR && settings_value("Realtime In Monitor", 1) < 0.5f)) {
        v->present = 0;
        return;
    }
    veh_view(v, SFX_OUT);
    veh_pose(v, o->pos, 0, o->vel);
    v->present = o->present;
    v->type0 = 0;
    v->rpm = o->rpm;
    v->throttle = o->throttle;
    v->idle_rpm = o->idle_rpm;
    v->max_rpm = o->max_rpm;
    v->shaft_rpm = o->shaft_rpm;
    v->torque = o->torque;
    if (o->present && v->gear_known && o->gear != v->gear && !o->silent_shifts) {
        float max_rpm = o->max_rpm > 0 ? o->max_rpm : 8000.0f;
        if (o->gear > v->gear && v->gear >= 0) veh_shift(v, 1, o->rpm / max_rpm, o->speed_frac);
        else if (o->gear < v->gear && o->gear != 0) veh_shift(v, 0, o->rpm / max_rpm, o->speed_frac);
    }
    v->gear = o->gear;
    v->gear_known = 1;
    if (!o->present) return;
    if (o->backfire >= 1 && o->backfire <= 3) veh_ask(v, VS_BACKFIRE + o->backfire - 1, 2, 1.0f, 1.0f, 0);
    if (o->fire > 0) veh_ask(v, VS_FIRE, 2, o->fire, 1.0f, 0);
    if (o->horn) veh_ask(v, VS_HORN, 1, 1.0f, 1.0f, 0);
    if (o->impact_impulse > 0) veh_hit(v, o->impact_kind, o->impact_impulse, o->impact_pt);
    /* Its body scraping, as the car the camera follows (sub_5B2180: every car's sound object asks 39, priority 1). */
    if (o->scrape > 0) veh_ask(v, VS_SCRAPE, 1, clamp01(o->scrape), o->scrape_pitch, o->scrape_pt);
    if (o->replayed) {
        /* A replayed car's wind and brakes are not heard unless it is the one watched; its tyres are (spec_son 3.5). */
        SoundCarState s;
        int w;
        memset(&s, 0, sizeof(s));
        s.speed = sqrtf(o->vel[0] * o->vel[0] + o->vel[1] * o->vel[1] + o->vel[2] * o->vel[2]);
        for (w = 0; w < 4; w++) {
            s.roll_id[w] = o->roll_id[w];
            s.skid_id[w] = o->skid_id[w];
            s.rp_contact[w] = o->rp_contact[w];
            s.rp_skid[w] = o->rp_skid[w];
        }
        car_tyres_replay(v, &s);
    }
}

/* The listener of the frame drawn (spec_son 2.4): the camera, the horizontal right of its heading; its velocity is
   that of its own moves between two frames (a jump faster than half the speed of sound is a cut: no velocity). The
   right is the image's: the view's up x forward (track.c view_frame, race.c fx_frame), (fz, 0, -fx) for the heading
   (fx, fz), the car's -x when it looks along its -z (the car's +x is its left). Until 4 December 2026 it was the
   opposite, (-fz, 0, fx): every car on the image's right was heard on the left (test word "soundlog": "image right"
   with a pan of -1; PORTING "Multiplayer: the sound, the damaged AI cars and their hubs"). */
void sound_listener(const float eye[3], const float target[3], int inside) {
    float fx = target[0] - eye[0], fz = target[2] - eye[2], n = sqrtf(fx * fx + fz * fz);
    memcpy(g_ear.pos, eye, sizeof(g_ear.pos));
    memcpy(g_ear.at, eye, sizeof(g_ear.at));
    g_ear.right[0] = n > 1e-4f ? fz / n : -1.0f;
    g_ear.right[1] = 0;
    g_ear.right[2] = n > 1e-4f ? -fx / n : 0.0f;
    g_ear.fwd[0] = n > 1e-4f ? fx / n : 0.0f;
    g_ear.fwd[1] = 0;
    g_ear.fwd[2] = n > 1e-4f ? fz / n : -1.0f;
    g_ear.inside = inside;
    g_ear.vel_given = 0;
    g_ear.vol = 1.0f;
    if (!g_ear.valid) {
        memcpy(g_ear.seen, eye, sizeof(g_ear.seen));
        g_ear.seen_t = g_car_clock;
        memset(g_ear.vel, 0, sizeof(g_ear.vel));
        g_ear.valid = 1;
    }
}

/* The camera manager's frame (sub_43C7B0): the current camera's method 8 gives the listener's point (its ListenerPos
   when the CAM file set one, else its position), method 9 its ListenerVol, set as the sound object's level of every
   voice (method 22); the velocity is the watched car's while the vehicle's cameras are the current set, else the
   camera's own. Its orientation stays the camera's. */
void sound_listener_cam(const float pos[3], const float vel[3], float vol) {
    if (pos) memcpy(g_ear.pos, pos, sizeof(g_ear.pos));
    g_ear.vel_given = vel != 0;
    if (vel) memcpy(g_ear.given_vel, vel, sizeof(g_ear.given_vel));
    g_ear.vol = vol;
}

static void ear_velocity(void) {
    double el = g_car_clock - g_ear.seen_t;
    float v[3], c = settings_value("Speed Of Sound", 300.0f);
    int k;
    if (!g_ear.valid || el <= 1e-4) return;
    for (k = 0; k < 3; k++) v[k] = (float)((g_ear.at[k] - g_ear.seen[k]) / el);
    if (g_ear.vel_given) memcpy(g_ear.vel, g_ear.given_vel, sizeof(g_ear.vel));
    else if (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 0.25f * c * c) memcpy(g_ear.vel, v, sizeof(v));
    else memset(g_ear.vel, 0, sizeof(g_ear.vel));
    memcpy(g_ear.seen, g_ear.at, sizeof(g_ear.seen));
    g_ear.seen_t = g_car_clock;
}

static void emitters_frame(float dt);

/* Once per step of the field, after its cars: every vehicle's frame, the ambience, then the voices. */
void sound_field_frame(float dt) {
    uint64_t t0 = prof_now();
    int i;
    if (!g_ready) return;
    ear_velocity();
    for (i = 0; i < g_veh_cap; i++) veh_frame(g_veh[i]);
    emitters_frame(dt);
    voices_frame();
    slog_frame();
    prof_add(PROF_SOUND, prof_now() - t0);
}

void sound_car_camera(float distance) {
    (void)distance;
}

/* ---- track: the ambience (spec_son 7) ---- */

static AudioSample *ambient_file(const char *rel) {
    return sound_file(rel, AUDIO_GROUP_TRACK | (port_on(PORT_MONO_SOUNDS) ? AUDIO_MONO : 0));
}

void sound_track_load(const char *gdb_path) {
    int i;
    (void)gdb_path;
    if (!g_ready) return;
    sound_track_unload();
    audio_load_stats(0, 0, 0, 0, 0);
    /* The start lights' sounds come from the lights (sound_lights_at), without Doppler, on a voice's own range. */
    voice_init(&g_light_red, ambient_file("Ambient\\startlight_red.wav"), 1.0f, 0, VF_NO_DOPPLER);
    voice_init(&g_light_green, ambient_file("Ambient\\startlight_greenGO.wav"), 1.0f, 0, VF_NO_DOPPLER);
    voice_init(&g_screenshot, ambient_file("Ambient\\screenshot.wav"), 1.0f, 0, VF_NO_DOPPLER | VF_CENTRE | VF_FLAT);
    g_race_start = 0;
    g_pit = resolve_from(g_sound_dir, "Pit\\pitSounds.mp3", g_pit_path, sizeof(g_pit_path));
    for (i = 0; i < 3; i++) {
        char rel[48];
        snprintf(rel, sizeof(rel), "Ambient\\thunder_%d.wav", i + 1);
        g_thunder[i] = ambient_file(rel);
    }
    memset(g_light_pos, 0, sizeof(g_light_pos));
    g_crowd_level = 0.25f;
    g_crowd_timer = 0;
    g_race_phase = 0;
    g_track_loaded = 1;
    load_report("track sounds", "");
}

void sound_track_unload(void) {
    int i, k;
    if (!g_ready) return;
    for (i = 0; i < g_emit_count; i++) {
        for (k = 0; k < 3; k++) voice_stop(&g_emit[i].voice[k]);
    }
    g_emit_count = 0;
    voice_stop(&g_light_red);
    voice_stop(&g_light_green);
    voice_stop(&g_screenshot);
    audio_stream_stop(AUDIO_STREAM_VOICE);
    /* Sound::Post (sub_54B4F0): the spotter's object emptied, its queue and its stream (sub_54FE10). */
    spotter_post();
    audio_stream_stop(AUDIO_STREAM_PIT);
    audio_free_group(AUDIO_GROUP_TRACK);
    g_pit = 0;
    memset(&g_light_red, 0, sizeof(g_light_red));
    memset(&g_light_green, 0, sizeof(g_light_green));
    memset(&g_screenshot, 0, sizeof(g_screenshot));
    g_light_red.handle = g_light_green.handle = g_screenshot.handle = -1;
    g_race_start = 0;
    memset(g_wheelgun, 0, sizeof(g_wheelgun));
    memset(g_thunder, 0, sizeof(g_thunder));
    /* The port's weather sounds (their thunders in the track's group, the rain's stream). */
    audio_stream_stop(AUDIO_STREAM_AMBIENT);
    g_wx_rain_on = 0;
    g_wx_loaded = g_wx_clap_n = g_wx_roll_n = 0;
    memset(g_wx_clap, 0, sizeof(g_wx_clap));
    memset(g_wx_roll, 0, sizeof(g_wx_roll));
    g_track_loaded = 0;
}

void sound_lights_at(const float pos[3]) {
    memcpy(g_light_pos, pos, sizeof(g_light_pos));
}

/* An object of the scene that sounds (the SCN's Special2: 1 crowd, 2 air horns, 6 public address, 7 pit horn): its
   samples of GameData\Sounds\Ambient, when the installation has them, and the player file's range of its kind. */
void sound_emitter(int type, const float pos[3]) {
    Emitter *e;
    int k;
    if (!g_ready || !g_track_loaded || (type != 1 && type != 2 && type != 6 && type != 7 && type != SOUND_HELICOPTER)) return;
    if (g_emit_count == g_emit_cap) {
        int cap = g_emit_cap ? 2 * g_emit_cap : 16;
        Emitter *ne;
        /* The pool keeps pointers to the voices: none may be in place while the table moves. */
        for (k = 0; k < g_emit_count; k++) {
            int j;
            for (j = 0; j < 3; j++) voice_stop(&g_emit[k].voice[j]);
        }
        ne = realloc(g_emit, (size_t)cap * sizeof(*ne));
        if (!ne) return;
        g_emit = ne;
        g_emit_cap = cap;
    }
    e = &g_emit[g_emit_count];
    memset(e, 0, sizeof(*e));
    e->type = type;
    memcpy(e->pos, pos, sizeof(e->pos));
    e->period = type == 6 ? 5.0f : type == 7 ? 1.0e30f : type == SOUND_HELICOPTER ? 0.0f : 1.0f;
    e->timer = e->period + 1.5f * rnd();
    for (k = 0; k < 3; k++) voice_init(&e->voice[k], 0, 1.0f, 0, 0);
    if (type == 1) {
        voice_init(&e->voice[0], ambient_file("Ambient\\fans_normal_1.wav"), 1.0f, 1, VF_NO_DOPPLER | VF_RANDOM_START);
        voice_range(&e->voice[0], settings_value("Crowd Range", 75.0f), settings_value("Crowd Shape", 0.75f), settings_value("Crowd Ambient", 2.5f));
    } else if (type == 2) {
        for (k = 0; k < 3; k++) {
            char rel[48];
            snprintf(rel, sizeof(rel), "Ambient\\air_horns_%d.wav", k + 1);
            voice_init(&e->voice[k], ambient_file(rel), 1.0f, 0, VF_NO_DOPPLER);
            voice_range(&e->voice[k], settings_value("Airhorn Range", 75.0f), settings_value("Airhorn Shape", 0.75f),
                        settings_value("Airhorn Ambient", 2.5f));
        }
    } else if (type == 6) {
        voice_init(&e->voice[0], ambient_file("Ambient\\announcer_1.wav"), 1.0f, 1, VF_NO_DOPPLER | VF_RANDOM_START);
        voice_range(&e->voice[0], settings_value("Public Address Range", 50.0f), settings_value("Public Address Shape", 0.75f),
                    settings_value("Public Address Ambient", 2.5f));
    } else if (type == SOUND_HELICOPTER) {
        /* The scene's HELICOPTER instance (sub_5515B0, made by the track's load sub_48BD00): Ambient\helicopter.wav in a
           loop at gain 1, on the PLR's Helicopter Range / Shape / Ambient. */
        voice_init(&e->voice[0], ambient_file("Ambient\\helicopter.wav"), 1.0f, 1, 0);
        voice_range(&e->voice[0], settings_value("Helicopter Range", 75.0f), settings_value("Helicopter Shape", 0.7f),
                    settings_value("Helicopter Ambient", 2.5f));
        e->timer = 0;
    } else {
        voice_init(&e->voice[0], ambient_file("Ambient\\pithorn.wav"), 1.0f, 0, VF_NO_DOPPLER);
        voice_range(&e->voice[0], settings_value("Pithorn Range", 30.0f), settings_value("Pithorn Shape", 0.45f),
                    settings_value("Pithorn Ambient", 1.5f));
    }
    g_emit_count++;
}

void sound_race_phase(int phase, float value) {
    g_race_phase = phase;
    g_race_value = value;
}

/* The crowd's level (sub_54A6B0 as a landmark), aimed at every 0.4 s and moved by 0.05 at most: by session, and in
   a qualifying or a race by the phase race.c gives (sound_race_phase): 5 running (value: the session's or the race's
   progress 0..1), 8 over (value: seconds since), 4 the lights (value: seconds to the green), 1..3 grid and formation. */
static float crowd_target(void) {
    float v = g_race_value, t;
    switch (g_session) {
    case 3: return 0.28f;
    case 4: return 0.31f;
    case 5:
        if (g_race_phase == 5) return clampf(v * v * 0.6f + 0.5f, 0.5f, 1.0f);
        if (g_race_phase == 8) return clampf(1.0f - v * 0.008f, 0.5f, 1.0f);
        return 0.34f;
    case 6: return 0.32f;
    case 7:
        if (g_race_phase == 1 || g_race_phase == 2) return 0.44f;
        if (g_race_phase == 3) return 0.5f;
        if (g_race_phase == 4) return clampf(1.0f - (v + 5.0f) * 0.03f, 0.5f, 1.0f);
        if (g_race_phase == 5) {
            t = 0.5f - v;
            return clampf(2.0f * t * t + 0.5f, 0.5f, 1.0f);
        }
        if (g_race_phase == 8) return clampf(1.0f - v * 0.003f, 0.5f, 1.0f);
        return 0.38f;
    default: return 0.25f;
    }
}

static void emitters_frame(float dt) {
    float fx = settings_value("SoundFX Volume", 1.0f);
    int i, k;
    if (!g_track_loaded) return;
    g_crowd_timer -= dt;
    if (g_crowd_timer <= 0) {
        float target = crowd_target();
        if (target > g_crowd_level) g_crowd_level = fminf(g_crowd_level + 0.05f, target);
        else g_crowd_level = fmaxf(g_crowd_level - 0.05f, target);
        g_crowd_timer += 0.4f;
        if (g_crowd_timer <= 0) g_crowd_timer = 0;
    }
    for (i = 0; i < g_emit_count; i++) {
        Emitter *e = &g_emit[i];
        e->timer -= dt;
        if (e->timer > 0) continue;
        e->timer = e->period;
        if (g_car_mode == SOUND_CAR_OFF) continue;
        if (e->type == 1) {
            if (g_session != 0) voice_ask(&e->voice[0], 2, e->pos, 0, g_crowd_level * fx, 1.0f, 1);
            else voice_stop(&e->voice[0]);
        } else if (e->type == 2) {
            if (g_session != 0 && rnd() < g_crowd_level * 0.15f) {
                for (k = 0; k < 3 && !voice_sounding(&e->voice[k]); k++) {
                }
                if (k == 3) voice_ask(&e->voice[(int)(rnd() * 3.0f) % 3], 0, e->pos, 0, fx, 1.0f, 1);
            }
        } else if (e->type == 6) {
            if (!voice_sounding(&e->voice[0]) && g_race_phase != 2) voice_ask(&e->voice[0], 0, e->pos, 0, fx, 1.0f, 1);
        } else if (e->type == SOUND_HELICOPTER) {
            /* Every frame, priority 2, from the instance (spec_son 7). */
            voice_ask(&e->voice[0], 2, e->pos, 0, fx, 1.0f, 1);
        }
    }
}

void sound_crowd(float distance) {
    (void)distance;
}

void sound_event(int event) {
    Veh *v = g_veh_cap > 0 ? g_veh[0] : 0;
    float fx = settings_value("SoundFX Volume", 1.0f);
    if (!g_ready) return;
    switch (event) {
    /* The start lights (spec_son 7; sub_486D90 as a landmark): from the lights' place, priority 3. */
    case SOUND_EV_LIGHT_RED: voice_ask(&g_light_red, 3, g_light_pos, 0, fx, 1.0f, 0); break;
    case SOUND_EV_LIGHT_GREEN: voice_ask(&g_light_green, 3, g_light_pos, 0, fx, 1.0f, 0); break;
    case SOUND_EV_SCREENSHOT: voice_ask(&g_screenshot, 2, g_ear.pos, 0, fx, 1.0f, 1); break;
    /* The player's car's own (spec_commandes 4.6, 6.3, 8): volume 1 - 0.15 u and pitch 1 + 0.1 n for the two toggles. */
    case SOUND_EV_LIMITER: veh_ask(v, VS_LIMITER, 2, 1.0f - 0.15f * rnd(), 1.0f + 0.1f * rnd_signed(), 0); break;
    case SOUND_EV_LAUNCH: veh_ask(v, VS_LAUNCH, 2, 1.0f - 0.15f * rnd(), 1.0f + 0.1f * rnd_signed(), 0); break;
    case SOUND_EV_SEAT: veh_ask(v, VS_SEAT, 1, 1.0f, 1.0f, 0); break;
    case SOUND_EV_MIRROR: veh_ask(v, VS_MIRROR, 1, 1.0f, 1.0f, 0); break;
    default: break;
    }
}

int sound_event_ready(int event) {
    if (!g_ready) return 0;
    if (event == SOUND_EV_SCREENSHOT) return g_screenshot.handle >= 0;
    return 1;
}

void sound_vehicle_ask(int car, int id, int prio, float vol, float pitch) {
    Veh *v = car >= 0 ? veh_at(car, 0) : 0;
    if (!g_ready || !v || !v->loaded || id < 0 || id >= VS_SOUNDS) return;
    /* A replayed vehicle's sound (sub_491C60 class 2, sub-type 0 -> sub_5AFDA0): asked as the car's own, at its pose. */
    veh_ask(v, id, prio, vol, pitch, 0);
}

int sound_chat_in(float volume) {
    /* The chat box's sound of a new line (sub_4BD200 -> sub_54AA40(4): options\chatMessageIn.wav of SoundDir, one of the
       game's system sounds as the thunder is), read at the first line; not installed with the game: nothing then. */
    if (!g_ready) return 0;
    if (!g_chat_tried) {
        g_chat_tried = 1;
        g_chat_in = sound_file("options\\chatMessageIn.wav", AUDIO_GROUP_UI);
    }
    if (!g_chat_in) return 0;
    audio_play(g_chat_in, AUDIO_BUS_AMBIENT, clamp01(volume) * 2.0f, 0, 1.0f, 0);
    return 1;
}

int sound_thunder(int file, float volume) {
    AudioSample *s;
    if (!g_ready || file < 1 || file > 3) return 0;
    s = g_thunder[file - 1];
    if (!s) return 0;
    /* One of the game's system sounds (spec_son 7): played at the storm's intensity alone. */
    audio_play(s, AUDIO_BUS_AMBIENT, clamp01(volume) * 2.0f, 0, 1.0f, 0);
    return 1;
}

/* ---- the port's weather sounds (~Weather Sounds; not the game's: the pack of packs/weather/, its LICENSE.md) ----
   rain_loop.wav, thunderclap1..8.wav (near strikes) and rolling_thunder1..5.wav (far ones) of ~Weather Sounds
   Folder (plat_weather_dir: weather/ beside the program). The rain is streamed from its file (no memory held); the
   thunders are loaded with the session when its weather has storms (sound_weather_session). The variants are drawn from
   a sequence of their own (never gamerand.h, never the simulation's). */

static float wx_rnd(void) {
    unsigned x = g_wx_rs;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_wx_rs = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static int wx_file(const char *name, char *out, size_t cap) {
    const char *dir = settings_string("~Weather Sounds Folder", plat_weather_dir());
    PlatStat st;
    if (!dir || !dir[0]) return 0;
    snprintf(out, cap, "%s/%s", dir, name);
    return plat_stat(out, &st) == 0 && !st.is_dir;
}

void sound_weather_session(int storms) {
    char path[PATH_CAP], name[48];
    int i;
    if (!g_ready || !port_on(PORT_WEATHER_SOUNDS)) return;
    g_wx_rain_path[0] = 0;
    if (wx_file("rain_loop.wav", path, sizeof(path))) str_copy(g_wx_rain_path, sizeof(g_wx_rain_path), path);
    if (!storms || g_wx_loaded) return;
    /* The thunders, once per track (freed with the track's sounds), only for a weather with storms. */
    g_wx_clap_n = g_wx_roll_n = 0;
    for (i = 0; i < WX_CLAPS; i++) {
        snprintf(name, sizeof(name), "thunderclap%d.wav", i + 1);
        if (wx_file(name, path, sizeof(path)) && (g_wx_clap[g_wx_clap_n] = audio_sample(path, AUDIO_GROUP_TRACK)) != 0) g_wx_clap_n++;
    }
    for (i = 0; i < WX_ROLLS; i++) {
        snprintf(name, sizeof(name), "rolling_thunder%d.wav", i + 1);
        if (wx_file(name, path, sizeof(path)) && (g_wx_roll[g_wx_roll_n] = audio_sample(path, AUDIO_GROUP_TRACK)) != 0) g_wx_roll_n++;
    }
    g_wx_loaded = 1;
    {
        char line[200];
        snprintf(line, sizeof(line), "sound: weather sounds of %s: %d thunderclaps, %d rolling thunders, rain loop %s",
                 settings_string("~Weather Sounds Folder", plat_weather_dir()), g_wx_clap_n, g_wx_roll_n, g_wx_rain_path[0] ? "found" : "absent");
        glview_log(line);
    }
}

int sound_weather_thunder(float distance, float intensity) {
    AudioSample *s;
    float v, fx = settings_value("SoundFX Volume", 1.0f);
    int near = distance < 1500.0f;
    if (!g_ready || !port_on(PORT_WEATHER_SOUNDS)) return 0;
    /* A near strike claps, a far one rolls; when the pack lacks one kind the other stands for it. */
    if (near && !g_wx_clap_n) near = 0;
    if (!near && !g_wx_roll_n) near = 1;
    s = near ? (g_wx_clap_n ? g_wx_clap[(int)(wx_rnd() * g_wx_clap_n) % g_wx_clap_n] : 0)
             : (g_wx_roll_n ? g_wx_roll[(int)(wx_rnd() * g_wx_roll_n) % g_wx_roll_n] : 0);
    if (!s) return 0;
    /* Louder the nearer: full at 400 m, a quarter at 6 km and beyond, times the storm's intensity. */
    v = 1.0f - 0.75f * clamp01((distance - 400.0f) / 5600.0f);
    v *= 0.35f + 0.65f * clamp01(intensity);
    audio_play(s, AUDIO_BUS_AMBIENT, clamp01(v * fx) * 1.6f, (wx_rnd() - 0.5f) * 0.8f, 0.97f + 0.06f * wx_rnd(), 0);
    return 1;
}

void sound_weather_rain(float rain) {
    float v, fx;
    if (!g_ready) return;
    if (!port_on(PORT_WEATHER_SOUNDS) || !g_wx_rain_path[0] || !(rain > 0.0f)) {
        if (g_wx_rain_on) {
            audio_stream_stop(AUDIO_STREAM_AMBIENT);
            g_wx_rain_on = 0;
        }
        return;
    }
    fx = settings_value("SoundFX Volume", 1.0f);
    /* The rain's strength (its share h, 0..1) heard through its square root; the cockpit muffles it. */
    v = sqrtf(clamp01(rain)) * (g_ear.inside ? 0.45f : 0.85f) * clamp01(fx);
    if (!g_wx_rain_on || !audio_stream_busy(AUDIO_STREAM_AMBIENT)) {
        audio_stream_play(AUDIO_STREAM_AMBIENT, g_wx_rain_path, AUDIO_BUS_AMBIENT, v, 1);
        g_wx_rain_on = 1;
        g_wx_rain_vol = v;
    } else if (fabsf(v - g_wx_rain_vol) > 0.01f) {
        audio_stream_volume(AUDIO_STREAM_AMBIENT, v);
        g_wx_rain_vol = v;
    }
}

int sound_surface(const char *tdf_sound, int wet) {
    if (!tdf_sound) return wet ? SOUND_SURF_WET : SOUND_SURF_DRY;
    if (strncasecmp(tdf_sound, "grass", 5) == 0) return SOUND_SURF_GRASS;
    if (strncasecmp(tdf_sound, "gravel", 6) == 0) return SOUND_SURF_GRAVEL;
    if (strncasecmp(tdf_sound, "dirt", 4) == 0 || strncasecmp(tdf_sound, "sand", 4) == 0) return SOUND_SURF_DIRT;
    if (strncasecmp(tdf_sound, "rumble", 6) == 0) return SOUND_SURF_RUMBLE;
    if (strncasecmp(tdf_sound, "wet", 3) == 0) return SOUND_SURF_WET;
    return wet ? SOUND_SURF_WET : SOUND_SURF_DRY;
}
