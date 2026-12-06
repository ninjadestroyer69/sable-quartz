/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "movie.h"

#include "audio.h"
#include "bink.h"
#include "common.h"
#include "display.h"
#include "fsutil.h"
#include "gfx.h"
#include "glview.h"
#include "intro.h"
#include "mas.h"
#include "plat.h"
#include "port.h"
#include "rfm.h"
#include "settings.h"
#include "ui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The game's Bink videos (movie.h), written from spec_pc_video 4.7, 9.9 and 9.15 (prose; the sub_ numbers are
   landmarks only). */

static char g_root[PATH_CAP];
static void (*g_log)(const char *line);

void movie_init(const char *root, void (*log)(const char *line)) {
    str_copy(g_root, sizeof(g_root), root ? root : "");
    g_log = log;
}

static void say(const char *line) {
    if (g_log) g_log(line);
}

/* The menus' archives (the OSC's Source_MAS), while they are open. */
static const MasLibrary *g_library;

/* The dedicated program (movie.h movie_none): no video opens. */
static int g_none;

void movie_none(void) {
    g_none = 1;
    say("movie: none in the dedicated program (rFactor Dedicated.exe has no video player: its Bink opener, sub_5DA390, "
        "returns nothing): no start video, no menu background, no championship video, no video texture");
}

void movie_set_library(const MasLibrary *lib) {
    g_library = lib;
}

/* A video of the menus, as the game opens one (sub_5E5980, sub_5DE270): the path; when it gives no file, the file's
   own name (what follows the last separator) in the archives the engine holds open, read whole and played from
   memory. In the menus those archives are the OSC's Source_MAS ones. */
static BinkFile *open_video(const char *path, int sound) {
    BinkFile *b = g_none ? 0 : bink_open(path, sound);
    const char *s, *t, *name;
    const MasFile *f;
    if (b || !g_library || g_none) return b;
    s = strrchr(path, '/');
    t = strrchr(path, 92);
    if (t > s) s = t;
    name = s ? s + 1 : path;
    f = mas_find(g_library, name);
    if (f && f->data && f->size) {
        uint8_t *copy = (uint8_t *)malloc(f->size);
        size_t size = f->size;
        if (copy) memcpy(copy, f->data, size);
        mas_release(f);
        if (copy) {
            char line[200];
            b = bink_open_memory(copy, size, sound);
            snprintf(line, sizeof(line), "movie: %s: no such file; %s of the menus' archives %s", path, name, b ? "played" : "not a video");
            say(line);
        }
    }
    return b;
}

static float clamp01(float v) {
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* ---- the frames on textures ----
   The game copies each frame into a texture the GPU draws (sub_510640: A8R8G8B8, a square at least as large as the
   video, the video's part sampled; the port: a texture of the video's own size, the same texels). The CPU writes a
   texture in place (gfx_tex_face): three of them in turn, a frame going to one the GPU no longer reads (the cockpit's
   faces do the same: while frame M is built the GPU has finished frame M - 3). */
#define PICS 3
typedef struct Pictures {
    GlTex tex[PICS];
    unsigned shown[PICS]; /* the frame that replaced it (its last use was the one before) */
    int cur, w, h;
    uint8_t *rgba;        /* the frame decoded */
    int pending;          /* rgba holds a frame not yet on a texture */
    uint64_t upload_us;
} Pictures;

static void pics_free(Pictures *p) {
    int i;
    for (i = 0; i < PICS; i++) {
        if (p->tex[i].tex) glview_free_tex(p->tex[i].tex);
    }
    free(p->rgba);
    memset(p, 0, sizeof(*p));
}

/* Three black textures of w x h (the game fills its texture with black before the first frame). */
static int pics_make(Pictures *p, int w, int h) {
    size_t n = (size_t)w * (size_t)h, i;
    unsigned now = glview_frame_number();
    int k;
    memset(p, 0, sizeof(*p));
    p->w = w;
    p->h = h;
    p->rgba = (uint8_t *)malloc(n * 4u);
    if (!p->rgba) return 0;
    for (i = 0; i < n; i++) {
        p->rgba[i * 4] = p->rgba[i * 4 + 1] = p->rgba[i * 4 + 2] = 0;
        p->rgba[i * 4 + 3] = 255;
    }
    for (k = 0; k < PICS; k++) {
        p->tex[k] = glview_upload_face(p->rgba, w, h);
        if (!p->tex[k].tex || p->tex[k].w != w || p->tex[k].h != h) {
            /* No room in the GPU's memory for the video's size: no picture. */
            pics_free(p);
            return 0;
        }
        /* Clamped: the video's edges sample nothing of the other side. */
        gfx_tex_repeat(p->tex[k].tex, 0);
        p->shown[k] = now - 2u;
    }
    return 1;
}

/* The frame decoded onto the next texture once the GPU no longer reads it (else at the next frame). */
static void pics_put(Pictures *p) {
    unsigned now;
    int s;
    uint64_t t0;
    if (!p->pending) return;
    now = glview_frame_number();
    s = (p->cur + 1) % PICS;
    if (now - p->shown[s] < 2u) return;
    t0 = thread_now_us();
    glview_write_rect(p->tex[s].tex, p->w, p->h, p->rgba, 0, 0, p->w, p->h);
    p->upload_us += thread_now_us() - t0;
    p->shown[p->cur] = now;
    p->cur = s;
    p->pending = 0;
}

static unsigned pics_tex(const Pictures *p) {
    return p->tex[p->cur].tex;
}

/* ---- paths ---- */

/* A path of the game ("MovieFiles\ISILogo.bik", "RFM\SRGrandPrix05.bik") found without case under the game folder.
   */
static int game_file(const char *rel, char *out, size_t cap) {
    return g_root[0] && rel[0] && resolve_from(g_root, rel, out, cap);
}

/* A folder key of Config.ini (the current rFm's ConfigOverrides first) with its trailing separator. */
static void config_dir(const char *key, const char *fallback, char *out, size_t cap) {
    size_t n;
    rfm_config_value(g_root, key, fallback, out, cap);
    n = strlen(out);
    if (n > 0 && out[n - 1] != '\\' && out[n - 1] != '/' && n + 1 < cap) {
        out[n] = '\\';
        out[n + 1] = 0;
    }
}

/* ---- the full-screen videos (sub_48F2E0) ---- */

/* The first key of the game's keyboard held (its DIK code), 0 for none. */
static int key_down(void) {
    unsigned char down[256];
    int k;
    plat_keys(down);
    for (k = 1; k < 256; k++) {
        if (down[k]) return k;
    }
    return 0;
}

/* The key that ends a video (133, "any key"): the game's keyboard has a key held (spec 9.15: a key still held from
   before ends the next video too); the console's pad stands for it (~Pad Skips Videos). Returns the key's code, 256
   for the pad, 0 for nothing. */
static int skip_held(const PlatPad *pad) {
    int k = key_down();
    if (k) return k;
    return port_on(PORT_PAD_SKIPS_VIDEOS) && (pad->buttons != 0 || pad->touches > 0) ? 256 : 0;
}

typedef struct FullCtx {
    Pictures *p; /* 0: the black texture (nothing drawn: the frame begins cleared) */
    float x, y, w, h;
} FullCtx;

/* The video over the interface's zone, stretched without keeping its proportions; the screen around it cleared. */
static void full_draw(void *ctx) {
    const FullCtx *c = (const FullCtx *)ctx;
    if (c->p) glview_draw_tex(pics_tex(c->p), c->x, c->y, c->w, c->h);
}

/* One picture presented through the limiter (sub_510580: every picture of a video goes through Max Framerate); a frame
   decoded goes onto its texture once the picture is begun (the PC's renderer opens its frame there). */
static void full_present(FullCtx *c) {
    glview_begin();
    if (c->p) pics_put(c->p);
    full_draw(c);
    display_limit_screen();
    glview_swap();
}

/* The sound decoded so far given to the mixer, as much as its ring takes; without the output it is dropped. More than
   4 s waiting (an output that stopped taking it) is dropped from its start. */
static int feed_sound(BinkFile *b, int fed) {
    int n, given;
    const int16_t *pcm = bink_sound_peek(b, &n);
    int rate = bink_sound_rate(b);
    if (n <= 0) return 0;
    if (!fed) {
        bink_sound_drop(b, n);
        return 0;
    }
    given = audio_stream_push(AUDIO_STREAM_MOVIE, pcm, n);
    bink_sound_drop(b, given);
    bink_sound_peek(b, &n);
    if (rate > 0 && n > rate * 4) bink_sound_drop(b, n - rate * 4);
    return given;
}

static const char *base_name(const char *path) {
    const char *s = strrchr(path, '/'), *t = strrchr(path, '\\');
    if (t > s) s = t;
    return s ? s + 1 : path;
}

int movie_play(const char *path) {
    BinkFile *b;
    Pictures pics;
    FullCtx ctx;
    const UiZone *z;
    PlatPad pad;
    int sound, fed = 0, music_was, frames, decoded = 0, last = -1, shown = 0, skipped = -1, skip_key = 0, error = 0, k, queued = 0;
    double fps, given = 0.0;
    uint64_t t0, t_end, heap0, heap1, dec_us, conv_us;
    char line[600], why[80];
    PlatPad skip_pad;
    /* The sound output (the start's videos come before the sound system: it is opened here, audio_init being done
       once). */
    sound = audio_init();
    memset(&skip_pad, 0, sizeof(skip_pad));
    heap0 = plat_heap_used();
    b = open_video(path, sound);
    if (!b) {
        /* No file: nothing, at once (no cursor, no music, no fade). */
        snprintf(line, sizeof(line), "movie: %s not played (%s)", base_name(path), bink_error());
        say(line);
        return 0;
    }
    if (!pics_make(&pics, bink_width(b), bink_height(b))) {
        snprintf(line, sizeof(line), "movie: %s not played (no room for its %dx%d pictures)", base_name(path), bink_width(b), bink_height(b));
        say(line);
        bink_close(b);
        return 0;
    }
    heap1 = plat_heap_used();
    frames = bink_frames(b);
    fps = bink_fps(b);
    /* The cursor hidden, the menus' music paused while it plays (the rest of the sound left as it is). */
    display_cursor_show(0);
    music_was = audio_stream_busy(AUDIO_STREAM_MUSIC) && !audio_stream_paused(AUDIO_STREAM_MUSIC);
    if (music_was) audio_stream_pause(AUDIO_STREAM_MUSIC, 1);
    z = display_zone();
    ctx.p = &pics;
    ctx.x = (float)z->x, ctx.y = (float)z->y, ctx.w = (float)z->w, ctx.h = (float)z->h;
    /* The texture filled with black, presented once before the first frame. */
    full_present(&ctx);
    /* Its sound at SoundFX Volume (Bink's volume: the player file's value x 32768, its unity). */
    if (bink_sound_rate(b) > 0) {
        fed = audio_stream_feed(AUDIO_STREAM_MOVIE, AUDIO_BUS_MOVIE, clamp01(settings_value("SoundFX Volume", 1.0f)), bink_sound_rate(b));
    }
    t0 = thread_now_us();
    while (1) {
        /* One frame (sub_5E5CE0): decoded when its time has come (the video's own rate, in real time; at most one a
           turn, none skipped), else the one on the screen drawn again. */
        uint64_t due = t0 + (uint64_t)((double)decoded * 1000000.0 / fps);
        if (!pics.pending && thread_now_us() >= due) {
            int f = bink_next(b, pics.rgba);
            if (f < 0 || f <= last) {
                error = f < 0;
                break; /* an error, or a file shorter than its header: the end */
            }
            last = f;
            decoded++;
            pics.pending = 1;
            given += feed_sound(b, fed);
            /* The last frame decoded ends the loop before it is presented (spec 9.15). */
            if (frames > 0 && f >= frames - 1) break;
        }
        full_present(&ctx);
        shown++;
        /* The inputs read, the key tested, then one turn of the message loop (its sleep, spec 9.6). */
        memset(&pad, 0, sizeof(pad));
        plat_pad_read(&pad);
        skip_key = skip_held(&pad);
        if (skip_key) {
            skip_pad = pad;
            skipped = last;
            memset(&pad, 0, sizeof(pad));
            plat_pad_read(&pad);
            break;
        }
        display_loop_sleep(plat_focus());
        given += feed_sound(b, fed);
    }
    t_end = thread_now_us();
    /* The end: identity to black in 0.25 s over the picture on the screen, black presented twice, black to identity in
       0.25 s (none of the fades with WindowedMode=1); then closed, the music again. The cursor is the menus' to show. */
    intro_fade(2, 0, 0.25f, full_draw, &ctx);
    ctx.p = 0;
    for (k = 0; k < 2; k++) full_present(&ctx);
    intro_fade(0, 2, 0.25f, full_draw, &ctx);
    if (fed) {
        queued = audio_stream_queued(AUDIO_STREAM_MOVIE);
        audio_stream_stop(AUDIO_STREAM_MOVIE);
    }
    bink_times(b, &dec_us, &conv_us);
    if (skipped >= 0 && skip_key == 256) snprintf(why, sizeof(why), ", ended by the pad (buttons 0x%x, %d touches)", skip_pad.buttons, skip_pad.touches);
    else if (skipped >= 0) snprintf(why, sizeof(why), ", ended by the key %d", skip_key);
    else why[0] = 0;
    snprintf(line, sizeof(line),
             "movie: %s %dx%d at %.3f fps, %d frames, sound %d Hz x%d%s (%.2f s given to the mixer, %.2f s of it played); %d decoded, "
             "%d pictures in %.2f s%s%s; decode %.2f ms, conversion %.2f ms, upload %.2f ms a frame; heap +%u KiB, textures %u KiB",
             base_name(path), bink_width(b), bink_height(b), fps, frames, bink_sound_rate(b), bink_sound_channels(b),
             fed ? " at SoundFX Volume" : (bink_sound_rate(b) ? " (no output)" : ""),
             bink_sound_rate(b) ? given / bink_sound_rate(b) : 0.0, bink_sound_rate(b) ? (given - queued) / bink_sound_rate(b) : 0.0, decoded,
             shown, (double)(t_end - t0) * 1e-6,
             why, error ? ", decoding error" : "", decoded ? (double)dec_us / 1000.0 / decoded : 0.0,
             decoded ? (double)conv_us / 1000.0 / decoded : 0.0, decoded ? (double)pics.upload_us / 1000.0 / decoded : 0.0,
             (unsigned)(heap1 > heap0 ? (heap1 - heap0) >> 10 : 0), (unsigned)((size_t)pics.w * (size_t)pics.h * 4u * PICS >> 10));
    say(line);
    if (error) {
        snprintf(line, sizeof(line), "movie: %s: %s", base_name(path), bink_error());
        say(line);
    }
    bink_close(b);
    pics_free(&pics);
    if (music_was) audio_stream_pause(AUDIO_STREAM_MUSIC, 0);
    return 1;
}

int movie_play_dir(const char *name, int play_movies) {
    char dir[128], rel[PATH_CAP], path[PATH_CAP];
    if (play_movies && settings_value("Play Movies", 1.0f) < 0.5f) return 0;
    config_dir("MovieDir", "MovieFiles\\", dir, sizeof(dir));
    snprintf(rel, sizeof(rel), "%s%s", dir, name);
    if (!game_file(rel, path, sizeof(path))) {
        char line[PATH_CAP + 64];
        snprintf(line, sizeof(line), "movie: %s not played (no such file)", rel);
        say(line);
        return 0;
    }
    return movie_play(path);
}

/* ---- the videos' folders in the log (port tool: a console's log tells which files its copy of the game holds) ---- */

/* The .bik files of a folder of the game (rel as Config.ini names it): "absent" without the folder. */
static void bik_list(const char *rel, char *out, size_t cap) {
    char path[PATH_CAP], *names = 0;
    const char *p;
    int n, i;
    size_t len, used = 0;
    out[0] = 0;
    if (!rel[0] || !game_file(rel, path, sizeof(path)) || (n = dir_list(path, &names)) < 0) {
        str_copy(out, cap, "absent");
        free(names);
        return;
    }
    for (i = 0, p = names; i < n; i++, p += strlen(p) + 1) {
        len = strlen(p);
        if (len < 4 || strcasecmp(p + len - 4, ".bik") != 0 || used + len + 2 >= cap) continue;
        snprintf(out + used, cap - used, "%s%s", used ? " " : "", p);
        used = strlen(out);
    }
    if (!used) str_copy(out, cap, "no .bik");
    free(names);
}

/* Once at start (whatever autotest.txt says): where the game looks for its videos with the profile's series, and what
   those folders hold. MovieDir: the current rFm's ConfigOverrides, else Config.ini (spec 9.15; RallyWorld names
   MOVIEFILES\RW\, absent from the installation: the game plays no video of the start then); GamesDir (rFm\, the menus'
   backgrounds <rFm>.bik, never overridden) and OptionsAnim (UIData\Movies\, a Bink widget's Caption1 looked for there
   too). */
static void folders_line(void) {
    const Rfm *rfm = rfm_current();
    char dir[128], ini_dir[128], games[128], anim[128], rel[PATH_CAP], path[PATH_CAP];
    char list[256], ini_list[256], games_list[256], anim_list[256], line[1400];
    int i, from_rfm = 0;
    for (i = 0; rfm && i < rfm->config_count; i++) {
        if (strcasecmp(rfm->config_key[i], "MovieDir") == 0) from_rfm = 1;
    }
    config_dir("MovieDir", "MovieFiles\\", dir, sizeof(dir));
    bik_list(dir, list, sizeof(list));
    if (from_rfm) {
        size_t n;
        rfm_config_ini_value(g_root, "MovieDir", "MovieFiles\\", ini_dir, sizeof(ini_dir));
        n = strlen(ini_dir);
        if (n > 0 && ini_dir[n - 1] != '\\' && ini_dir[n - 1] != '/' && n + 1 < sizeof(ini_dir)) str_copy(ini_dir + n, sizeof(ini_dir) - n, "\\");
        bik_list(ini_dir, ini_list, sizeof(ini_list));
        snprintf(line, sizeof(line),
                 "movie: MovieDir %s (the ConfigOverrides of %s.rfm): %s; the start's and the championship's videos are looked for "
                 "there only, as the game; Config.ini's %s (the series without that override): %s",
                 dir, rfm->stem, list, ini_dir, ini_list);
    } else {
        snprintf(line, sizeof(line), "movie: MovieDir %s (Config.ini): %s", dir, list);
    }
    say(line);
    config_dir("GamesDir", "rFm\\", games, sizeof(games));
    config_dir("OptionsAnim", "UIData\\Movies\\", anim, sizeof(anim));
    bik_list(games, games_list, sizeof(games_list));
    bik_list(anim, anim_list, sizeof(anim_list));
    rel[0] = 0;
    if (rfm && rfm->stem[0]) snprintf(rel, sizeof(rel), "%s%s.bik", games, rfm->stem);
    snprintf(line, sizeof(line),
             "movie: menu backgrounds: GamesDir %s: %s (this series' %s: %s); OptionsAnim %s: %s (only for a Bink widget whose "
             "Caption1 names them)",
             games, games_list, rel[0] ? rel : "<no rFm>", rel[0] && game_file(rel, path, sizeof(path)) ? "played in its pages"
                                                                                                           : "absent, its widgets draw nothing, as the game",
             anim, anim_list);
    say(line);
}

static int g_test_on, g_test_intro;

void movie_intro(void) {
    const Rfm *rfm = rfm_current();
    char name[96];
    say(bink_version());
    folders_line();
    if (g_test_on && !g_test_intro) {
        /* A test run (autotest.txt): the start's videos are skipped, as a key would skip them in the game, so that a
           test reaches its menus and its race in the same frames as before them (QuitAfter, steps=N). */
        say("movie: start videos skipped (autotest.txt; the test word introvideos plays them)");
        return;
    }
    movie_play_dir("ISILogo.bik", 0);
    /* The current rFm's file name without its extension (SRGrandPrix05.rfm: SRGrandPrix05.bik); PreGame.bik only when it
       did not play. */
    name[0] = 0;
    if (rfm && rfm->stem[0]) snprintf(name, sizeof(name), "%s.bik", rfm->stem);
    if (!name[0] || !movie_play_dir(name, 0)) movie_play_dir("PreGame.bik", 0);
}

static char g_test_movies[256];
static int g_test_check;

void movie_test_words(const char *text) {
    const char *t = text ? strstr(text, "movies=") : 0;
    size_t n = 0;
    g_test_on = text != 0;
    g_test_intro = text && strstr(text, "introvideos") != 0;
    g_test_check = text && strstr(text, "binkcheck") != 0;
    g_test_movies[0] = 0;
    if (!t) return;
    t += 7;
    while (t[n] && !isspace((unsigned char)t[n]) && n + 1 < sizeof(g_test_movies)) n++;
    memcpy(g_test_movies, t, n);
    g_test_movies[n] = 0;
}

void movie_test_run(void) {
    char *p = g_test_movies, *comma;
    if (g_test_check) {
        char line[120];
        uint64_t t0 = thread_now_us();
        int bad = bink_conversion_check();
        snprintf(line, sizeof(line), "binkcheck: conversion against its C steps: %d rows of 64 differ of 8192 (%.1f ms)", bad,
                 (double)(thread_now_us() - t0) / 1000.0);
        say(line);
        g_test_check = 0;
    }
    while (p && *p) {
        comma = strchr(p, ',');
        if (comma) *comma = 0;
        if (*p) movie_play_dir(p, 0);
        p = comma ? comma + 1 : 0;
    }
    g_test_movies[0] = 0;
}

void movie_championship_race(int won_race, int season_ended, int drivers_first, int constructors_first) {
    if (won_race) movie_play_dir("winRace.bik", 1);
    if (season_ended && drivers_first) movie_play_dir("windrivers.bik", 1);
    if (season_ended && constructors_first) movie_play_dir("winconstructors.bik", 1);
}

void movie_championship_track(const char *track_path) {
    char name[96];
    const char *base;
    if (!track_path || !track_path[0]) return;
    base = base_name(track_path);
    snprintf(name, sizeof(name), "%s.bik", base);
    movie_play_dir(name, 1);
}

void movie_championship_start(void) {
    movie_play_dir("Championship.bik", 1);
}

/* ---- the menus' animated backgrounds (Generic_BinkAnimation and the widgets above it, sub_505640) ---- */

#define ANIMS 4
typedef struct Anim {
    char key[PATH_CAP]; /* the file asked, as the widget names it */
    int used, missing, still;
    BinkFile *b;
    Pictures pics;
    float pause;            /* between two rounds (Caption2's first number, s) */
    double pause_left;
    uint64_t due, last_us;  /* the next frame's time; the last animation's */
    unsigned drawn;         /* the main loop's frame it was last drawn in */
    int last_frame;
    size_t heap;            /* the heap its opening took */
} Anim;

static Anim g_anim[ANIMS];
static unsigned g_loop;
/* "prof movie:" since the last line. */
static struct {
    unsigned frames, loops, opened;
    uint64_t decode_us, convert_us, upload_us, worst_us;
} g_ps;

static void anim_free(Anim *a) {
    if (a->b) bink_close(a->b);
    pics_free(&a->pics);
    memset(a, 0, sizeof(*a));
}

void movie_widgets_forget(void) {
    int i;
    for (i = 0; i < ANIMS; i++) {
        if (g_anim[i].used) anim_free(&g_anim[i]);
    }
}

void movie_widgets_frame(void) {
    static uint64_t t_line;
    uint64_t now = thread_now_us();
    int i;
    g_loop++;
    for (i = 0; i < ANIMS; i++) {
        /* Not drawn in the frame before: its widget is gone (sub_508020 closes it). */
        if (g_anim[i].used && g_loop - g_anim[i].drawn > 1u) anim_free(&g_anim[i]);
    }
    /* The "prof movie:" line every 5 s while backgrounds play (the menus have no block of measures of their own). */
    if (!t_line) t_line = now;
    if (now - t_line >= 5000000ull) {
        char line[400];
        t_line = now;
        movie_prof_line(line, sizeof(line));
        if (line[0]) say(line);
    }
}

/* The widget's file as the game names it, "" when it has none. */
static int widget_file(const Gizmo *g, char *out, size_t cap) {
    const Rfm *rfm;
    char dir[128];
    out[0] = 0;
    if (strcasecmp(g->kind, "APP_PICTURE_TEAMTHEMEMAINBINK") == 0 || strcasecmp(g->kind, "APP_PICTURE_TEAMTHEMELOGOBINK") == 0) {
        /* GamesDir + the current rFm's file name without its extension (+ "_logo"), whatever Caption1 says. */
        rfm = rfm_current();
        if (rfm && rfm->stem[0]) {
            config_dir("GamesDir", "rFm\\", dir, sizeof(dir));
            snprintf(out, cap, "%s%s%s.bik", dir, rfm->stem, strcasecmp(g->kind, "APP_PICTURE_TEAMTHEMELOGOBINK") == 0 ? "_logo" : "");
        }
        return 1;
    }
    if (strcasecmp(g->kind, "APP_PICTURE_TEAMCOLOREDBINK") == 0 || strcasecmp(g->kind, "GENERIC_BINKANIMATION") == 0) {
        str_copy(out, cap, g->caption);
        str_trim(out);
        return 1;
    }
    return 0;
}

/* Caption2 "no" or "off": the first frame only; else its first number is the pause between two rounds. */
static int caption_still(const char *c) {
    char t[48];
    str_copy(t, sizeof(t), c);
    str_trim(t);
    return strcasecmp(t, "no") == 0 || strcasecmp(t, "off") == 0;
}

static Anim *anim_open(const Gizmo *g, const char *rel) {
    Anim *a = 0;
    char path[PATH_CAP], line[2 * PATH_CAP + 120], rel2[PATH_CAP];
    size_t heap0;
    int i, found;
    for (i = 0; i < ANIMS; i++) {
        if (g_anim[i].used && strcasecmp(g_anim[i].key, rel) == 0) return &g_anim[i];
    }
    for (i = 0; i < ANIMS && !a; i++) {
        if (!g_anim[i].used) a = &g_anim[i];
    }
    if (!a) return 0;
    memset(a, 0, sizeof(*a));
    a->used = 1;
    a->drawn = g_loop;
    str_copy(a->key, sizeof(a->key), rel);
    /* As named (the game folder), else under OptionsAnim; else the widget has no picture. */
    found = game_file(rel, path, sizeof(path));
    rel2[0] = 0;
    if (!found) {
        char dir[128];
        config_dir("OptionsAnim", "UIData\\Movies\\", dir, sizeof(dir));
        snprintf(rel2, sizeof(rel2), "%s%s", dir, rel);
        found = game_file(rel2, path, sizeof(path));
    }
    heap0 = plat_heap_used();
    /* Opened without sound (BINKSNDTRACK with no track), on its first frame. */
    a->b = found && !g_none ? bink_open(path, 0) : open_video(rel, 0);
    if (a->b) found = 1;
    if (!a->b || !pics_make(&a->pics, bink_width(a->b), bink_height(a->b))) {
        if (!found) {
            /* Both places the game looks (spec 9.15): the widget draws nothing. */
            snprintf(line, sizeof(line), "movie: background %s: no such file, nor %s (nothing drawn, as the game)", rel, rel2);
        } else {
            snprintf(line, sizeof(line), "movie: background %s: %s", rel, !a->b ? bink_error() : "no room for its pictures");
        }
        say(line);
        if (a->b) bink_close(a->b);
        a->b = 0;
        a->missing = 1;
        return a;
    }
    a->last_frame = bink_next(a->b, a->pics.rgba);
    a->pics.pending = a->last_frame >= 0;
    pics_put(&a->pics);
    a->heap = plat_heap_used() - heap0;
    /* UI Background Animation off, or Caption2 "no" / "off": the first frame only (the console may ask the same of
       every background: ~Still Menu Videos). */
    a->still = settings_value("UI Background Animation", 1.0f) < 0.5f || caption_still(g->caption2) || port_on(PORT_STILL_MENU_VIDEOS);
    a->pause = a->still ? 0.0f : (float)atof(g->caption2);
    if (a->pause < 0.0f) a->pause = 0.0f;
    a->last_us = thread_now_us();
    a->due = a->last_us + (uint64_t)(1000000.0 / bink_fps(a->b));
    g_ps.opened++;
    snprintf(line, sizeof(line), "movie: background %s %dx%d at %.3f fps, %d frames%s, pause %.2f s; heap +%u KiB, textures %u KiB", rel,
             bink_width(a->b), bink_height(a->b), bink_fps(a->b), bink_frames(a->b), a->still ? ", first frame only" : ", looped", (double)a->pause,
             (unsigned)(a->heap >> 10), (unsigned)((size_t)a->pics.w * (size_t)a->pics.h * 4u * PICS >> 10));
    say(line);
    return a;
}

/* Once a frame of the menus: the pause between rounds counted down with the frame's time, then a frame when its time
   has come (the video's rate, real time); after the last the pause starts again: the video loops. */
static void anim_step(Anim *a) {
    uint64_t now = thread_now_us();
    double dt = (double)(now - a->last_us) * 1e-6;
    a->last_us = now;
    if (!a->b) return;
    if (!a->still) {
        if (a->pause_left > 0.0) {
            a->pause_left -= dt;
            if (a->pause_left <= 0.0) a->due = now;
        } else if (!a->pics.pending && now >= a->due) {
            uint64_t t0 = now, us;
            uint64_t d0, c0, d1, c1;
            int f;
            bink_times(a->b, &d0, &c0);
            f = bink_next(a->b, a->pics.rgba);
            bink_times(a->b, &d1, &c1);
            us = thread_now_us() - t0;
            if (f >= 0) {
                a->pics.pending = 1;
                g_ps.frames++;
                g_ps.decode_us += d1 - d0;
                g_ps.convert_us += c1 - c0;
                if (us > g_ps.worst_us) g_ps.worst_us = us;
                if (bink_frames(a->b) > 0 ? f >= bink_frames(a->b) - 1 : f < a->last_frame) {
                    /* The last frame: the pause before the next round. */
                    a->pause_left = a->pause;
                    g_ps.loops++;
                }
                a->last_frame = f;
            }
            a->due += (uint64_t)(1000000.0 / bink_fps(a->b));
            /* A display slower than the video slows it down (none skipped). */
            if (a->due < now) a->due = now;
        }
    }
    {
        uint64_t u0 = a->pics.upload_us;
        pics_put(&a->pics);
        g_ps.upload_us += a->pics.upload_us - u0;
    }
}

int movie_widget_draw(const Gizmo *g, int w, int h) {
    char rel[PATH_CAP];
    Anim *a;
    float sx, sy, sw, sh;
    if (!widget_file(g, rel, sizeof(rel))) return 0;
    if (!rel[0]) return 1;
    a = anim_open(g, rel);
    if (!a) return 1;
    /* One step a frame, whichever widget of the file is drawn first (one decoder per file, as the game's). */
    if (a->drawn != g_loop) {
        a->drawn = g_loop;
        anim_step(a);
    }
    if (a->missing || !a->b) return 1;
    /* At the gizmo's place, at the video's own size in the menus' units: the game names the widget's surface after the
       video and gives it the video's width and height when it opens it (sub_506810: "binkASurf", sub_515950), whatever
       the gizmo's Width_Height. The real game (21 November 2026 capture, OWChallenge06's 800 x 336 banner, gizmo 515 x
       147 at 0, 0) shows the whole video over the top of the page's background, the left panel and the bar over it. */
    (void)w;
    (void)h;
    ui_rect_to_screen(g->x, g->y, bink_width(a->b), bink_height(a->b), &sx, &sy, &sw, &sh);
    glview_draw_tex(pics_tex(&a->pics), sx, sy, sw, sh);
    return 1;
}

/* ---- a material's video (the scene's *.BIK textures) ----
   The game (sub_5D1B20, sub_5D1350, sub_5E6030): a texture named *.BIK is a Bink file opened without sound, its
   texture the video's size; each time a material takes the texture for a draw, and only with Play Movies, the next
   frame is decoded when the video's own clock says it is due (BinkWait) and copied into the texture; Bink goes back
   to the first frame after the last. Here one step a picture of the game at most (the texture is taken many times a
   picture), on the widgets' three textures in turn. */
#define MATVIDS 8
typedef struct MatVideo {
    char name[64];
    BinkFile *b;
    Pictures pics;
    uint64_t due;
    unsigned stepped;   /* the picture of the game it last moved in */
    int used;
    int still;          /* PORT_STILL_TRACK_VIDEOS: its first frame only (b is closed, one texture is kept) */
    size_t heap;
} MatVideo;
static MatVideo g_matvid[MATVIDS];
static struct {
    unsigned frames, opened;
    uint64_t decode_us, convert_us, upload_us, worst_us;
} g_ms;

int movie_texture_open(const char *name, uint8_t *data, size_t size) {
    MatVideo *m = 0;
    char line[320];
    size_t heap0 = plat_heap_used();
    double fps;
    int i, w, h, frames, play = settings_value("Play Movies", 1.0f) > 0.0f;
    for (i = 0; i < MATVIDS; i++) {
        if (g_matvid[i].used && strcasecmp(g_matvid[i].name, name) == 0) {
            free(data);
            return i + 1;
        }
    }
    for (i = 0; i < MATVIDS && !m; i++) {
        if (!g_matvid[i].used) m = &g_matvid[i];
    }
    if (!m) {
        free(data);
        snprintf(line, sizeof(line), "movie: texture %s: more than %d videos in a scene (not played)", name, MATVIDS);
        say(line);
        return 0;
    }
    memset(m, 0, sizeof(*m));
    str_copy(m->name, sizeof(m->name), name);
    if (g_none) {
        /* (the dedicated program: the material keeps its first map, as the program's failed video texture) */
        free(data);
        return 0;
    }
    m->b = bink_open_memory(data, size, 0);
    if (!m->b || !pics_make(&m->pics, bink_width(m->b), bink_height(m->b))) {
        snprintf(line, sizeof(line), "movie: texture %s: %s", name, !m->b ? bink_error() : "no room for its pictures");
        say(line);
        if (m->b) bink_close(m->b);
        memset(m, 0, sizeof(*m));
        return 0;
    }
    m->used = 1;
    w = bink_width(m->b);
    h = bink_height(m->b);
    fps = bink_fps(m->b);
    frames = bink_frames(m->b);
    /* A material's map: its coordinates wrap like any other's. */
    for (i = 0; i < PICS; i++) gfx_tex_repeat(m->pics.tex[i].tex, 1);
    /* The port's choice PORT_STILL_TRACK_VIDEOS (the console): the first frame, decoded here, at the load, and no other;
       the decoder, its file and the spare pictures go at once, one texture stays. */
    m->still = port_on(PORT_STILL_TRACK_VIDEOS);
    if (m->still) {
        if (play && bink_next(m->b, m->pics.rgba) >= 0) {
            m->pics.pending = 1;
            pics_put(&m->pics);
        }
        bink_close(m->b);
        m->b = 0;
        for (i = 0; i < PICS; i++) {
            if (i != m->pics.cur && m->pics.tex[i].tex) {
                glview_free_tex(m->pics.tex[i].tex);
                m->pics.tex[i].tex = 0;
            }
        }
        free(m->pics.rgba);
        m->pics.rgba = 0;
    }
    m->due = thread_now_us();
    m->stepped = glview_frame_number() - 1u;
    /* The file's bytes were the caller's before the call: a closed video (still) can leave less than it found. */
    m->heap = plat_heap_used() > heap0 ? plat_heap_used() - heap0 : 0;
    g_ms.opened++;
    snprintf(line, sizeof(line), "movie: texture %s %dx%d at %.3f fps, %d frames, looped while drawn%s; heap +%u KiB (its file %u KiB), textures %u KiB",
             name, w, h, fps, frames,
             !play ? " (Play Movies off: never)" : m->still ? " (~Still Track Videos: its first frame only, then closed)" : "",
             (unsigned)(m->heap >> 10), (unsigned)(size >> 10), (unsigned)((size_t)w * (size_t)h * 4u * (m->still ? 1u : PICS) >> 10));
    say(line);
    return (int)(m - g_matvid) + 1;
}

unsigned movie_texture(int id) {
    MatVideo *m;
    unsigned frame = glview_frame_number();
    if (id < 1 || id > MATVIDS || !g_matvid[id - 1].used) return 0;
    m = &g_matvid[id - 1];
    if (m->b && m->stepped != frame) {
        uint64_t now = thread_now_us();
        m->stepped = frame;
        if (!m->still && settings_value("Play Movies", 1.0f) > 0.0f && !m->pics.pending && now >= m->due) {
            uint64_t d0, c0, d1, c1, us;
            int f;
            bink_times(m->b, &d0, &c0);
            f = bink_next(m->b, m->pics.rgba);
            bink_times(m->b, &d1, &c1);
            us = thread_now_us() - now;
            if (f >= 0) {
                m->pics.pending = 1;
                g_ms.frames++;
                g_ms.decode_us += d1 - d0;
                g_ms.convert_us += c1 - c0;
                if (us > g_ms.worst_us) g_ms.worst_us = us;
            }
            m->due += (uint64_t)(1000000.0 / bink_fps(m->b));
            /* Not taken for a while, or a display slower than the video: it goes on from where it is (none skipped). */
            if (m->due < now) m->due = now;
        }
        {
            uint64_t u0 = m->pics.upload_us;
            pics_put(&m->pics);
            g_ms.upload_us += m->pics.upload_us - u0;
        }
    }
    return pics_tex(&m->pics);
}

void movie_textures_close(void) {
    int i;
    for (i = 0; i < MATVIDS; i++) {
        if (g_matvid[i].b) bink_close(g_matvid[i].b);
        pics_free(&g_matvid[i].pics);
    }
    memset(g_matvid, 0, sizeof(g_matvid));
}

void movie_prof_line(char *out, size_t cap) {
    int i, open = 0, mats = 0;
    size_t heap = 0, tex = 0;
    out[0] = 0;
    for (i = 0; i < ANIMS; i++) {
        if (g_anim[i].used && g_anim[i].b) {
            open++;
            heap += g_anim[i].heap;
            tex += (size_t)g_anim[i].pics.w * (size_t)g_anim[i].pics.h * 4u * PICS;
        }
    }
    for (i = 0; i < MATVIDS; i++) {
        if (g_matvid[i].used) {
            mats++;
            heap += g_matvid[i].heap;
            tex += (size_t)g_matvid[i].pics.w * (size_t)g_matvid[i].pics.h * 4u * (g_matvid[i].still ? 1u : PICS);
        }
    }
    if (mats || g_ms.frames) {
        /* The scene's video textures (the session's own line: they play while the track is drawn). */
        snprintf(out, cap,
                 "prof movie: %d video textures, %u frames decoded (%u opened); decode %.2f ms, conversion %.2f ms, upload %.2f ms a frame, "
                 "worst %.2f ms; heap %u KiB, textures %u KiB",
                 mats, g_ms.frames, g_ms.opened, g_ms.frames ? (double)g_ms.decode_us / 1000.0 / g_ms.frames : 0.0,
                 g_ms.frames ? (double)g_ms.convert_us / 1000.0 / g_ms.frames : 0.0, g_ms.frames ? (double)g_ms.upload_us / 1000.0 / g_ms.frames : 0.0,
                 (double)g_ms.worst_us / 1000.0, (unsigned)(heap >> 10), (unsigned)(tex >> 10));
        memset(&g_ms, 0, sizeof(g_ms));
        return;
    }
    if (!open && !g_ps.frames) return;
    snprintf(out, cap,
             "prof movie: %d backgrounds open, %u frames decoded (%u rounds, %u opened); decode %.2f ms, conversion %.2f ms, upload %.2f ms "
             "a frame, worst %.2f ms; heap %u KiB, textures %u KiB",
             open, g_ps.frames, g_ps.loops, g_ps.opened, g_ps.frames ? (double)g_ps.decode_us / 1000.0 / g_ps.frames : 0.0,
             g_ps.frames ? (double)g_ps.convert_us / 1000.0 / g_ps.frames : 0.0, g_ps.frames ? (double)g_ps.upload_us / 1000.0 / g_ps.frames : 0.0,
             (double)g_ps.worst_us / 1000.0, (unsigned)(heap >> 10), (unsigned)(tex >> 10));
    memset(&g_ps, 0, sizeof(g_ps));
}
