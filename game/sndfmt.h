/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Interleaved signed 16-bit PCM. loop_end is exclusive; without a smpl loop it spans the whole sample. */
typedef struct Pcm {
    int16_t *data;
    int frames;
    int channels;
    int rate;
    int loop_start, loop_end;
} Pcm;

/* RIFF WAVE with PCM 8/16/24/32-bit, IEEE float, MS ADPCM or IMA ADPCM data. */
int wav_decode(const uint8_t *data, size_t size, Pcm *out);
void pcm_free(Pcm *pcm);

/* Vehicle .sfx file. Sample values may carry a gain prefix ("3.0,Dir\file.wav"). */
enum { SFX_IN, SFX_OUT, SFX_VIEWS };
enum { SFX_COAST, SFX_POWER };
enum { SFX_DRY, SFX_WET, SFX_GRASS, SFX_DIRT, SFX_GRAVEL, SFX_RUMBLE, SFX_SURFACES };

#define SFX_ENGINE_MAX 5
#define SFX_SHIFTS 3     /* SHIFT_UP_n, SHIFT_DOWN_n, BACKFIRE_n; higher numbers are ignored */
#define SFX_VARIANTS 5   /* HIT_WALL_n, HIT_OTHERCAR_n */
#define SFX_PATH 96

typedef struct SfxSample {
    char path[SFX_PATH];
    float gain;
} SfxSample;

typedef struct SfxRpm {
    float min, max, natural;
    int set;
} SfxRpm;

typedef struct SfxTranny {
    float blend[2];      /* driveshaft rpm range blending sample 1 into 2 */
    float natural[2];    /* driveshaft rpm each sample was recorded at */
    float torque[2];     /* driveshaft torque (Nm) giving full volume */
} SfxTranny;

typedef struct SfxView {
    SfxSample engine[2][SFX_ENGINE_MAX];   /* [coast/power][index]; VS_*_ENGINE_n is the power layer */
    SfxRpm rpm[2][SFX_ENGINE_MAX];
    int engine_count[2];
    SfxSample starter;                     /* ENGINE_STARTER: loops while cranking */
    SfxSample starting;                    /* ENGINE_STARTING: one-shot */
    SfxSample shift_up[SFX_SHIFTS], shift_down[SFX_SHIFTS], backfire[SFX_SHIFTS];
    int shift_up_count, shift_down_count, backfire_count;
    SfxSample tranny[2][2];                /* [coast/power][1..2] */
    SfxTranny tranny_mix[2];
    float load_blend[2];                   /* throttle range where power replaces coast (linear) */
    SfxSample road[SFX_SURFACES];
    SfxSample skid[SFX_SURFACES];          /* rumble strips skid with the dry sample */
    SfxSample scrub;
    SfxSample scraping;
    SfxSample hit_wall[SFX_VARIANTS], hit_car[SFX_VARIANTS];
    int hit_wall_count, hit_car_count;
    SfxSample hit_cone;
    SfxSample brakes_low, brakes_high;
    SfxSample limiter, launch, wind, fire, horn, traction, seat, mirror;
} SfxView;

typedef struct SfxAtten {
    float range, shape, ambient;
} SfxAtten;

typedef struct Sfx {
    SfxView view[SFX_VIEWS];
    SfxAtten engine_atten, shift_atten, other_atten;
    float engine_min[2], engine_throttle[2], engine_rev[2];   /* [player, non-player] */
    float tranny_ramp_rpm;
    /* Speeds in m/s of wheel surface (rF compares wheel spin assuming a 0.3 m radius). */
    float brake_ramp_speed, brake_blend[2], brake_fade[2], brake_pressure;
} Sfx;

void sfx_defaults(Sfx *sfx);
/* Parses on top of what sfx already holds: the game reads default.sfx first and the car's file over it. */
void sfx_parse(Sfx *sfx, const char *text);
/* Copies every sample key the car file left empty from base, except engine layers and their RPM tables. */
void sfx_fill_missing(Sfx *sfx, const Sfx *base);
/* Engine layers without a complete RPM table get ranges spread evenly over idle..max. */
void sfx_infer_rpm(Sfx *sfx, float idle_rpm, float max_rpm);

/* The game's script files (the commentary script, spotter.c): Key=Value pairs with nested { } blocks. */
typedef struct ScriptNode {
    char *key;
    char *value;
    struct ScriptNode *child;
    struct ScriptNode *next;
} ScriptNode;

ScriptNode *script_parse(const char *text);
void script_free(ScriptNode *node);

