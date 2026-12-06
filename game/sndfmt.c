/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sndfmt.h"

#include "common.h"

#include <math.h>
#include <strings.h>

static unsigned rd16(const uint8_t *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int16_t clamp16(int v) {
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

static const int k_ima_index[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
static const int k_ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767,
};

static int ima_nibble(int nibble, int *pred, int *index) {
    int step = k_ima_step[*index];
    int diff = step >> 3;
    if (nibble & 1) diff += step >> 2;
    if (nibble & 2) diff += step >> 1;
    if (nibble & 4) diff += step;
    *pred += (nibble & 8) ? -diff : diff;
    if (*pred < -32768) *pred = -32768;
    if (*pred > 32767) *pred = 32767;
    *index += k_ima_index[nibble];
    if (*index < 0) *index = 0;
    if (*index > 88) *index = 88;
    return *pred;
}

/* Each block: per-channel 4-byte header, then 4-byte groups of 8 nibbles per channel in turn. */
static int decode_ima(const uint8_t *src, size_t size, int ch, int align, Pcm *out) {
    int per_block = (align - 4 * ch) * 2 / ch + 1;
    int blocks = (int)(size / (size_t)align);
    int b, c;
    if (align <= 4 * ch || blocks <= 0) {
        return 0;
    }
    out->data = malloc((size_t)blocks * (size_t)per_block * (size_t)ch * sizeof(int16_t));
    if (!out->data) return 0;
    out->frames = blocks * per_block;
    for (b = 0; b < blocks; b++) {
        const uint8_t *blk = src + (size_t)b * (size_t)align;
        int16_t *dst = out->data + (size_t)b * (size_t)per_block * (size_t)ch;
        for (c = 0; c < ch; c++) {
            int pred = (int16_t)rd16(blk + c * 4);
            int index = blk[c * 4 + 2] > 88 ? 88 : blk[c * 4 + 2];
            const uint8_t *p = blk + 4 * ch + c * 4;
            int n = 1;
            dst[c] = (int16_t)pred;
            while (n < per_block && p + 4 <= blk + align) {
                int k;
                for (k = 0; k < 4 && n < per_block; k++) {
                    dst[n * ch + c] = (int16_t)ima_nibble(p[k] & 15, &pred, &index);
                    n++;
                    if (n < per_block) {
                        dst[n * ch + c] = (int16_t)ima_nibble(p[k] >> 4, &pred, &index);
                        n++;
                    }
                }
                p += 4 * ch;
            }
        }
    }
    return 1;
}

static const int k_ms_adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
static const int k_ms_coef[7][2] = {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};

static int decode_msadpcm(const uint8_t *src, size_t size, int ch, int align, Pcm *out) {
    int per_block = (align - 7 * ch) * 2 / ch + 2;
    int blocks = (int)(size / (size_t)align);
    int b;
    if (ch > 2 || align <= 7 * ch || blocks <= 0) {
        return 0;
    }
    out->data = malloc((size_t)blocks * (size_t)per_block * (size_t)ch * sizeof(int16_t));
    if (!out->data) return 0;
    out->frames = blocks * per_block;
    for (b = 0; b < blocks; b++) {
        const uint8_t *p = src + (size_t)b * (size_t)align;
        const uint8_t *end = p + align;
        int16_t *dst = out->data + (size_t)b * (size_t)per_block * (size_t)ch;
        int coef[2][2], delta[2], s1[2], s2[2];
        int c, n = 0, hi = 1;
        for (c = 0; c < ch; c++) {
            int pi = p[c] > 6 ? 0 : p[c];
            coef[c][0] = k_ms_coef[pi][0];
            coef[c][1] = k_ms_coef[pi][1];
        }
        p += ch;
        for (c = 0; c < ch; c++) delta[c] = (int16_t)rd16(p + c * 2);
        p += 2 * ch;
        for (c = 0; c < ch; c++) s1[c] = (int16_t)rd16(p + c * 2);
        p += 2 * ch;
        for (c = 0; c < ch; c++) s2[c] = (int16_t)rd16(p + c * 2);
        p += 2 * ch;
        for (c = 0; c < ch; c++) {
            dst[c] = (int16_t)s2[c];
            dst[ch + c] = (int16_t)s1[c];
        }
        for (n = 2 * ch; n < per_block * ch && p < end; n++) {
            int c2 = n % ch;
            int nib = hi ? (*p >> 4) : (*p & 15);
            int sn = nib >= 8 ? nib - 16 : nib;
            int pred = ((s1[c2] * coef[c2][0]) + (s2[c2] * coef[c2][1])) >> 8;
            pred += sn * delta[c2];
            pred = clamp16(pred);
            s2[c2] = s1[c2];
            s1[c2] = pred;
            delta[c2] = (k_ms_adapt[nib] * delta[c2]) >> 8;
            if (delta[c2] < 16) delta[c2] = 16;
            dst[n] = (int16_t)pred;
            if (!hi) p++;
            hi = !hi;
        }
    }
    return 1;
}

int wav_decode(const uint8_t *data, size_t size, Pcm *out) {
    const uint8_t *fmt = 0;
    const uint8_t *body = 0;
    size_t fmt_size = 0, body_size = 0;
    size_t i = 12;
    unsigned tag, ch, bits, align;
    uint32_t rate;
    int loop_start = -1, loop_end = -1;
    size_t n, k;
    memset(out, 0, sizeof(*out));
    if (size < 12 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        return 0;
    }
    while (i + 8 <= size) {
        uint32_t len = rd32(data + i + 4);
        const uint8_t *chunk = data + i + 8;
        size_t avail = size - (i + 8);
        if (len > avail) len = (uint32_t)avail;
        if (memcmp(data + i, "fmt ", 4) == 0) {
            fmt = chunk;
            fmt_size = len;
        } else if (memcmp(data + i, "data", 4) == 0) {
            body = chunk;
            body_size = len;
        } else if (memcmp(data + i, "smpl", 4) == 0 && len >= 52 && rd32(chunk + 28) > 0) {
            loop_start = (int)rd32(chunk + 44);
            loop_end = (int)rd32(chunk + 48) + 1;
        }
        i += 8 + (size_t)len + (len & 1);
    }
    if (!fmt || fmt_size < 16 || !body) {
        return 0;
    }
    tag = rd16(fmt);
    ch = rd16(fmt + 2);
    rate = rd32(fmt + 4);
    align = rd16(fmt + 12);
    bits = rd16(fmt + 14);
    if (tag == 0xFFFE && fmt_size >= 26) {
        tag = rd16(fmt + 24);
    }
    if (ch < 1 || ch > 2 || rate < 1000 || rate > 192000) {
        return 0;
    }
    out->channels = (int)ch;
    out->rate = (int)rate;
    if (tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) {
        unsigned bytes = bits / 8;
        n = body_size / (bytes * ch);
        out->data = malloc((n ? n : 1) * ch * sizeof(int16_t));
        if (!out->data) return 0;
        for (k = 0; k < n * ch; k++) {
            const uint8_t *s = body + k * bytes;
            if (bytes == 1) out->data[k] = (int16_t)(((int)s[0] - 128) * 256); /* (a product: a negative value shifted is undefined) */
            else if (bytes == 2) out->data[k] = (int16_t)rd16(s);
            else out->data[k] = (int16_t)rd16(s + bytes - 2);
        }
        out->frames = (int)n;
    } else if (tag == 3 && bits == 32) {
        n = body_size / (4 * ch);
        out->data = malloc((n ? n : 1) * ch * sizeof(int16_t));
        if (!out->data) return 0;
        for (k = 0; k < n * ch; k++) {
            float f;
            uint32_t u = rd32(body + k * 4);
            memcpy(&f, &u, 4);
            out->data[k] = clamp16(file_ftoi(f * 32767.0f));
        }
        out->frames = (int)n;
    } else if (tag == 0x11 && bits == 4 && align) {
        if (!decode_ima(body, body_size, (int)ch, (int)align, out)) return 0;
    } else if (tag == 2 && bits == 4 && align) {
        if (!decode_msadpcm(body, body_size, (int)ch, (int)align, out)) return 0;
    } else {
        return 0;
    }
    if (out->frames <= 0) {
        pcm_free(out);
        return 0;
    }
    out->loop_start = 0;
    out->loop_end = out->frames;
    if (loop_start >= 0 && loop_end > loop_start + 16 && loop_end <= out->frames) {
        out->loop_start = loop_start;
        out->loop_end = loop_end;
    }
    return 1;
}

void pcm_free(Pcm *pcm) {
    free(pcm->data);
    memset(pcm, 0, sizeof(*pcm));
}

/* ---- .sfx ---- */

/* A sample's value as the game reads it (sub_5AF040, spec_son 1): sscanf "%f, %s" (a gain, a comma right after it, then
   the name) sets both; else "%s" sets the name alone and the gain stays as it was; the name stops at its first blank.
   A value without a word (an empty value: "VS_INSIDE_HORN=") matches neither: the sound stays as it was, default.sfx's
   or a line's read before (until 30 November 2026 the port emptied it: a car whose .sfx leaves a sound empty went
   silent where the game plays default.sfx's). */
static void set_sample(SfxSample *s, const char *value) {
    char buf[SFX_PATH + 16];
    char *path;
    char *end = 0;
    double gain;
    str_copy(buf, sizeof(buf), value);
    path = str_trim(buf);
    if (!path[0]) return;
    gain = strtod(path, &end);
    if (end && end != path && *end == ',') {
        char *name = end + 1;
        while (isspace((unsigned char)*name)) name++;
        if (*name) {
            s->gain = (float)gain;
            path = name;
        }
    }
    {
        /* The game reads the name with "%s" (sub_5AF040, spec_son 1): it stops at its first blank. */
        char *b = path;
        while (*b && !isspace((unsigned char)*b)) b++;
        *b = 0;
    }
    str_copy(s->path, sizeof(s->path), path);
}

static int tuple(const char *value, float *out, int max_out) {
    int count = 0;
    const char *p = value;
    while (*p && count < max_out) {
        char *end = 0;
        double v;
        while (*p && (*p == '(' || *p == ',' || isspace((unsigned char)*p))) p++;
        if (!*p || *p == ')') break;
        v = strtod(p, &end);
        if (end == p) break;
        out[count++] = (float)v;
        p = end;
    }
    return count;
}

static int surface_of(const char *name) {
    static const char *const names[SFX_SURFACES] = {"DRY", "WET", "GRASS", "DIRT", "GRAVEL", "RUMBLESTRIP"};
    int i;
    for (i = 0; i < SFX_SURFACES; i++) {
        if (strcasecmp(name, names[i]) == 0) return i;
    }
    return -1;
}

/* "NAME_3" -> stores into list[2] and raises count; numbers are 1-based. */
static void set_indexed(SfxSample *list, int *count, int max, const char *num, const char *value) {
    int n = atoi(num);
    if (n < 1 || n > max) return;
    set_sample(&list[n - 1], value);
    if (n > *count) *count = n;
}

static void parse_vs(Sfx *sfx, const char *key, const char *value) {
    SfxView *v;
    const char *rest;
    char surf[24];
    if (strncasecmp(key, "VS_INSIDE_", 10) == 0) {
        v = &sfx->view[SFX_IN];
        rest = key + 10;
    } else if (strncasecmp(key, "VS_OUTSIDE_", 11) == 0) {
        v = &sfx->view[SFX_OUT];
        rest = key + 11;
    } else {
        return;
    }
    if (strncasecmp(rest, "POWER_ENGINE_", 13) == 0) {
        set_indexed(v->engine[SFX_POWER], &v->engine_count[SFX_POWER], SFX_ENGINE_MAX, rest + 13, value);
    } else if (strncasecmp(rest, "COAST_ENGINE_", 13) == 0) {
        set_indexed(v->engine[SFX_COAST], &v->engine_count[SFX_COAST], SFX_ENGINE_MAX, rest + 13, value);
    } else if (strncasecmp(rest, "POWER_TRANNY_", 13) == 0 || strncasecmp(rest, "COAST_TRANNY_", 13) == 0) {
        int n = atoi(rest + 13);
        if (n >= 1 && n <= 2) set_sample(&v->tranny[rest[0] == 'P' || rest[0] == 'p' ? SFX_POWER : SFX_COAST][n - 1], value);
    } else if (strcasecmp(rest, "ENGINE_STARTING") == 0) {
        set_sample(&v->starting, value);
    } else if (strcasecmp(rest, "ENGINE_STARTER") == 0) {
        set_sample(&v->starter, value);
    } else if (strncasecmp(rest, "ENGINE_", 7) == 0 && isdigit((unsigned char)rest[7])) {
        set_indexed(v->engine[SFX_POWER], &v->engine_count[SFX_POWER], SFX_ENGINE_MAX, rest + 7, value);
    } else if (strncasecmp(rest, "SHIFT_UP_", 9) == 0) {
        set_indexed(v->shift_up, &v->shift_up_count, SFX_SHIFTS, rest + 9, value);
    } else if (strncasecmp(rest, "SHIFT_DOWN_", 11) == 0) {
        set_indexed(v->shift_down, &v->shift_down_count, SFX_SHIFTS, rest + 11, value);
    } else if (strncasecmp(rest, "BACKFIRE_", 9) == 0) {
        set_indexed(v->backfire, &v->backfire_count, SFX_SHIFTS, rest + 9, value);
    } else if (strncasecmp(rest, "HIT_WALL_", 9) == 0) {
        set_indexed(v->hit_wall, &v->hit_wall_count, SFX_VARIANTS, rest + 9, value);
    } else if (strncasecmp(rest, "HIT_OTHERCAR_", 13) == 0) {
        set_indexed(v->hit_car, &v->hit_car_count, SFX_VARIANTS, rest + 13, value);
    } else if (strncasecmp(rest, "ROADNOISE_", 10) == 0) {
        int s;
        str_copy(surf, sizeof(surf), rest + 10);
        s = surface_of(surf);
        if (s >= 0) set_sample(&v->road[s], value);
    } else if (strncasecmp(rest, "SKID_", 5) == 0) {
        int s;
        str_copy(surf, sizeof(surf), rest + 5);
        s = surface_of(surf);
        if (s >= 0) set_sample(&v->skid[s], value);
    } else if (strcasecmp(rest, "TIRE_SCRUB") == 0) {
        set_sample(&v->scrub, value);
    } else if (strcasecmp(rest, "SCRAPING") == 0) {
        set_sample(&v->scraping, value);
    } else if (strcasecmp(rest, "HIT_CONE") == 0) {
        set_sample(&v->hit_cone, value);
    } else if (strcasecmp(rest, "BRAKES_LOW") == 0) {
        set_sample(&v->brakes_low, value);
    } else if (strcasecmp(rest, "BRAKES_HIGH") == 0) {
        set_sample(&v->brakes_high, value);
    } else if (strcasecmp(rest, "SPEED_LIMITER_TOGGLE") == 0) {
        set_sample(&v->limiter, value);
    } else if (strcasecmp(rest, "LAUNCH_CONTROL_TOGGLE") == 0) {
        set_sample(&v->launch, value);
    } else if (strcasecmp(rest, "WIND_NOISE") == 0) {
        set_sample(&v->wind, value);
    } else if (strcasecmp(rest, "ON_FIRE") == 0) {
        set_sample(&v->fire, value);
    } else if (strcasecmp(rest, "HORN") == 0) {
        set_sample(&v->horn, value);
    } else if (strcasecmp(rest, "TRACTION_CONTROL") == 0) {
        set_sample(&v->traction, value);
    } else if (strcasecmp(rest, "SEAT") == 0) {
        set_sample(&v->seat, value);
    } else if (strcasecmp(rest, "MIRROR") == 0) {
        set_sample(&v->mirror, value);
    }
}

/* "EngRPMCoastInside" / "EngineRPMPowerOutside" -> view, layer. "Sound" means power; no layer name sets both
   (layer -1). */
static int rpm_key(const char *key, int *view, int *layer) {
    const char *p;
    if (strncasecmp(key, "EngineRPM", 9) == 0) p = key + 9;
    else if (strncasecmp(key, "EngRPM", 6) == 0) p = key + 6;
    else return 0;
    if (strncasecmp(p, "Coast", 5) == 0) *layer = SFX_COAST, p += 5;
    else if (strncasecmp(p, "Power", 5) == 0 || strncasecmp(p, "Sound", 5) == 0) *layer = SFX_POWER, p += 5;
    else *layer = -1;
    if (strcasecmp(p, "Inside") == 0) *view = SFX_IN;
    else if (strcasecmp(p, "Outside") == 0) *view = SFX_OUT;
    else return 0;
    return 1;
}

/* "TrannyPower2RPMTorqueOutside", "TrannyCoastBlendRPMInside". */
static void parse_tranny(Sfx *sfx, const char *key, const char *value) {
    const char *p = key + 6;
    int layer, view, n = 0;
    float t[2];
    size_t len = strlen(key);
    if (strncasecmp(p, "Coast", 5) == 0) layer = SFX_COAST;
    else if (strncasecmp(p, "Power", 5) == 0) layer = SFX_POWER;
    else return;
    p += 5;
    if (len > 6 && strcasecmp(key + len - 6, "Inside") == 0) view = SFX_IN;
    else if (len > 7 && strcasecmp(key + len - 7, "Outside") == 0) view = SFX_OUT;
    else return;
    if (tuple(value, t, 2) < 2) return;
    if (strncasecmp(p, "BlendRPM", 8) == 0) {
        sfx->view[view].tranny_mix[layer].blend[0] = t[0];
        sfx->view[view].tranny_mix[layer].blend[1] = t[1];
        return;
    }
    if (*p == '1') n = 0;
    else if (*p == '2') n = 1;
    else return;
    sfx->view[view].tranny_mix[layer].natural[n] = t[0];
    sfx->view[view].tranny_mix[layer].torque[n] = t[1];
}

static void parse_pair(Sfx *sfx, const char *key, const char *value, int *pend_view, int *pend_layer, int *pend_index) {
    float t[4];
    int view, layer;
    float f = (float)atof(value);
    *pend_index = -1;
    if (strncasecmp(key, "VS_", 3) == 0) {
        parse_vs(sfx, key, value);
    } else if (rpm_key(key, &view, &layer)) {
        int n = tuple(value, t, 4);
        if (n >= 4) {
            int i = file_ftoi(t[0]), l;
            for (l = 0; l < 2 && i >= 0 && i < SFX_ENGINE_MAX; l++) {
                SfxRpm *r = &sfx->view[view].rpm[l][i];
                if (layer >= 0 && l != layer) continue;
                r->min = t[1];
                r->max = t[2];
                r->natural = t[3];
                r->set = 7;
            }
        } else if (n == 1 && t[0] >= 0 && t[0] < SFX_ENGINE_MAX) {
            *pend_view = view;
            *pend_layer = layer;
            *pend_index = (int)t[0];
        }
    } else if (strcasecmp(key, "EngineLoadBlendInside") == 0 || strcasecmp(key, "EngineLoadBlendOutside") == 0) {
        if (tuple(value, t, 2) == 2) {
            SfxView *v = &sfx->view[key[15] == 'I' || key[15] == 'i' ? SFX_IN : SFX_OUT];
            if (t[0] >= t[1]) {
                float mid = 0.5f * (t[0] + t[1]);
                t[0] = mid;
                t[1] = mid + 0.001f;
            }
            v->load_blend[0] = t[0];
            v->load_blend[1] = t[1];
        }
    } else if (strcasecmp(key, "EngineRange") == 0) sfx->engine_atten.range = f;
    else if (strcasecmp(key, "EngineShape") == 0) sfx->engine_atten.shape = f;
    else if (strcasecmp(key, "EngineAmbient") == 0) sfx->engine_atten.ambient = f;
    else if (strcasecmp(key, "ShiftRange") == 0) sfx->shift_atten.range = f;
    else if (strcasecmp(key, "ShiftShape") == 0) sfx->shift_atten.shape = f;
    else if (strcasecmp(key, "ShiftAmbient") == 0) sfx->shift_atten.ambient = f;
    else if (strcasecmp(key, "OtherRange") == 0) sfx->other_atten.range = f;
    else if (strcasecmp(key, "OtherShape") == 0) sfx->other_atten.shape = f;
    else if (strcasecmp(key, "OtherAmbient") == 0) sfx->other_atten.ambient = f;
    else if (strcasecmp(key, "playerEngineVolumeMinimum") == 0) sfx->engine_min[0] = f;
    else if (strcasecmp(key, "playerEngineVolumeThrottleFraction") == 0) sfx->engine_throttle[0] = f;
    else if (strcasecmp(key, "playerEngineVolumeRevFraction") == 0) sfx->engine_rev[0] = f;
    else if (strcasecmp(key, "non-playerEngineVolumeMinimum") == 0) sfx->engine_min[1] = f;
    else if (strcasecmp(key, "non-playerEngineVolumeThrottleFraction") == 0) sfx->engine_throttle[1] = f;
    else if (strcasecmp(key, "non-playerEngineVolumeRevFraction") == 0) sfx->engine_rev[1] = f;
    else if (strcasecmp(key, "TrannyInitialRampRPM") == 0) sfx->tranny_ramp_rpm = f;
    else if (strncasecmp(key, "Tranny", 6) == 0) parse_tranny(sfx, key, value);
    else if (strcasecmp(key, "BrakeRampSpeed") == 0) sfx->brake_ramp_speed = f;
    else if (strcasecmp(key, "BrakePressure") == 0) {
        if (f > 0) sfx->brake_pressure = f;
    } else if (strcasecmp(key, "BrakeBlendSpeeds") == 0) {
        if (tuple(value, t, 2) == 2 && t[1] > t[0]) {
            sfx->brake_blend[0] = t[0];
            sfx->brake_blend[1] = t[1];
        }
    }
    /* Only the exact key counts: files where it got mangled ("BrakeFad46V8FPEngineeeds") keep the default. */
    else if (strcasecmp(key, "BrakeFadeSpeeds") == 0) tuple(value, sfx->brake_fade, 2);
}

/* Every sample of a view, for the gain's start (the game's entry starts with gain 1 and no name, sub_484960). */
static void view_gain_one(SfxView *v) {
    SfxSample *one[] = {&v->starter, &v->starting, &v->scrub, &v->scraping, &v->hit_cone, &v->brakes_low, &v->brakes_high, &v->limiter,
                        &v->launch, &v->wind, &v->fire, &v->horn, &v->traction, &v->seat, &v->mirror};
    size_t i;
    int k;
    for (i = 0; i < sizeof(one) / sizeof(one[0]); i++) one[i]->gain = 1.0f;
    for (k = 0; k < SFX_ENGINE_MAX; k++) v->engine[0][k].gain = v->engine[1][k].gain = 1.0f;
    for (k = 0; k < SFX_SHIFTS; k++) v->shift_up[k].gain = v->shift_down[k].gain = v->backfire[k].gain = 1.0f;
    for (k = 0; k < 2; k++) v->tranny[0][k].gain = v->tranny[1][k].gain = 1.0f;
    for (k = 0; k < SFX_SURFACES; k++) v->road[k].gain = v->skid[k].gain = 1.0f;
    for (k = 0; k < SFX_VARIANTS; k++) v->hit_wall[k].gain = v->hit_car[k].gain = 1.0f;
}

void sfx_defaults(Sfx *sfx) {
    int v, l;
    memset(sfx, 0, sizeof(*sfx));
    for (v = 0; v < SFX_VIEWS; v++) {
        SfxView *view = &sfx->view[v];
        view_gain_one(view);
        view->load_blend[0] = -1.0f;
        view->load_blend[1] = 0.0f;
        for (l = 0; l < 2; l++) {
            view->tranny_mix[l].blend[0] = 4096.0f;
            view->tranny_mix[l].blend[1] = 8192.0f;
            view->tranny_mix[l].natural[0] = view->tranny_mix[l].natural[1] = 8192.0f;
            view->tranny_mix[l].torque[0] = view->tranny_mix[l].torque[1] = 256.0f;
        }
    }
    sfx->engine_atten.range = 70.0f;
    sfx->engine_atten.shape = 1.0f;
    sfx->engine_atten.ambient = 14.0f;
    sfx->shift_atten = sfx->engine_atten;
    sfx->other_atten.range = 20.0f;
    sfx->other_atten.shape = 1.0f;
    sfx->other_atten.ambient = 6.0f;
    for (l = 0; l < 2; l++) {
        sfx->engine_min[l] = 0.35f;
        sfx->engine_throttle[l] = 0.40f;
        sfx->engine_rev[l] = 0.25f;
    }
    sfx->tranny_ramp_rpm = 1200.0f;
    sfx->brake_ramp_speed = 3.0f;
    sfx->brake_blend[0] = 18.0f;
    sfx->brake_blend[1] = 21.0f;
    sfx->brake_fade[0] = 36.0f;
    sfx->brake_fade[1] = 42.0f;
    sfx->brake_pressure = 0.125f;
}

void sfx_parse(Sfx *sfx, const char *text) {
    const char *line = text;
    int depth = 0;
    int pend_view = 0, pend_layer = 0, pend_index = -1;
    int block_view = 0, block_layer = 0, block_index = -1;
    while (line && *line) {
        const char *end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line) : strlen(line);
        char buf[256];
        char *s, *c, *eq;
        if (n >= sizeof(buf)) n = sizeof(buf) - 1;
        memcpy(buf, line, n);
        buf[n] = 0;
        line = end ? end + 1 : 0;
        c = strstr(buf, "//");
        if (c) *c = 0;
        s = str_trim(buf);
        while (*s == '{' || *s == '}') {
            if (*s == '{') {
                depth++;
                block_view = pend_view;
                block_layer = pend_layer;
                block_index = pend_index;
            } else if (depth > 0) {
                depth--;
                block_index = -1;
            }
            s = str_trim(s + 1);
        }
        eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        {
            char *key = str_trim(s);
            char *value = str_trim(eq + 1);
            char *brace = strchr(value, '{');
            if (brace && strncasecmp(key, "VS_", 3) != 0) *brace = 0;
            if (depth > 0 && block_index >= 0) {
                float f = (float)atof(value);
                int l;
                for (l = 0; l < 2; l++) {
                    SfxRpm *r = &sfx->view[block_view].rpm[l][block_index];
                    if (block_layer >= 0 && l != block_layer) continue;
                    if (strcasecmp(key, "MinimumRPM") == 0) { r->min = f; r->set |= 1; }
                    else if (strcasecmp(key, "MaximumRPM") == 0) { r->max = f; r->set |= 2; }
                    else if (strcasecmp(key, "NaturalRPM") == 0) { r->natural = f; r->set |= 4; }
                }
                continue;
            }
            parse_pair(sfx, key, value, &pend_view, &pend_layer, &pend_index);
            if (brace && pend_index >= 0) {
                depth++;
                block_view = pend_view;
                block_layer = pend_layer;
                block_index = pend_index;
            }
        }
    }
}

static void fill(SfxSample *dst, const SfxSample *src) {
    if (!dst->path[0] && src->path[0]) *dst = *src;
}

static void fill_list(SfxSample *dst, int *count, const SfxSample *src, int src_count) {
    int i;
    if (*count > 0) return;
    for (i = 0; i < src_count; i++) dst[i] = src[i];
    *count = src_count;
}

void sfx_fill_missing(Sfx *sfx, const Sfx *base) {
    int v, i;
    for (v = 0; v < SFX_VIEWS; v++) {
        SfxView *d = &sfx->view[v];
        const SfxView *s = &base->view[v];
        fill(&d->starter, &s->starter);
        fill(&d->starting, &s->starting);
        fill_list(d->shift_up, &d->shift_up_count, s->shift_up, s->shift_up_count);
        fill_list(d->shift_down, &d->shift_down_count, s->shift_down, s->shift_down_count);
        fill_list(d->backfire, &d->backfire_count, s->backfire, s->backfire_count);
        fill_list(d->hit_wall, &d->hit_wall_count, s->hit_wall, s->hit_wall_count);
        fill_list(d->hit_car, &d->hit_car_count, s->hit_car, s->hit_car_count);
        for (i = 0; i < SFX_SURFACES; i++) {
            fill(&d->road[i], &s->road[i]);
            fill(&d->skid[i], &s->skid[i]);
        }
        fill(&d->scrub, &s->scrub);
        fill(&d->scraping, &s->scraping);
        fill(&d->hit_cone, &s->hit_cone);
        fill(&d->brakes_low, &s->brakes_low);
        fill(&d->brakes_high, &s->brakes_high);
        fill(&d->limiter, &s->limiter);
        fill(&d->launch, &s->launch);
        fill(&d->wind, &s->wind);
        fill(&d->fire, &s->fire);
        fill(&d->horn, &s->horn);
        fill(&d->traction, &s->traction);
        fill(&d->seat, &s->seat);
        fill(&d->mirror, &s->mirror);
    }
}

void sfx_infer_rpm(Sfx *sfx, float idle_rpm, float max_rpm) {
    int v, l, i;
    if (idle_rpm < 300.0f) idle_rpm = 800.0f;
    if (max_rpm < idle_rpm + 1000.0f) max_rpm = idle_rpm + 6000.0f;
    for (v = 0; v < SFX_VIEWS; v++) {
        for (l = 0; l < 2; l++) {
            SfxView *view = &sfx->view[v];
            int n = view->engine_count[l];
            int complete = n > 0;
            float spacing;
            for (i = 0; i < n; i++) {
                if (view->rpm[l][i].set != 7) complete = 0;
            }
            if (complete || n == 0) continue;
            spacing = n > 1 ? (max_rpm - idle_rpm) / (float)(n - 1) : max_rpm - idle_rpm;
            for (i = 0; i < n; i++) {
                SfxRpm *r = &view->rpm[l][i];
                r->natural = n > 1 ? idle_rpm + spacing * (float)i : idle_rpm;
                r->min = i == 0 ? 1.0f : r->natural - 0.75f * spacing;
                r->max = i == n - 1 ? 30000.0f : r->natural + 0.75f * spacing;
                r->set = 7;
            }
        }
    }
}

/* ---- commentary script ---- */

typedef struct Lex {
    const char *p;
} Lex;

static void lex_skip(Lex *lx) {
    for (;;) {
        while (*lx->p && isspace((unsigned char)*lx->p)) lx->p++;
        if (lx->p[0] == '/' && lx->p[1] == '/') {
            while (*lx->p && *lx->p != '\n') lx->p++;
            continue;
        }
        break;
    }
}

static char *lex_until(Lex *lx, const char *stops) {
    const char *start = lx->p;
    const char *end;
    char *out;
    while (*lx->p && !strchr(stops, *lx->p) && !(lx->p[0] == '/' && lx->p[1] == '/')) lx->p++;
    end = lx->p;
    while (start < end && isspace((unsigned char)*start)) start++;
    while (end > start && isspace((unsigned char)end[-1])) end--;
    out = xmalloc((size_t)(end - start) + 1);
    memcpy(out, start, (size_t)(end - start));
    out[end - start] = 0;
    return out;
}

static ScriptNode *parse_nodes(Lex *lx);

static ScriptNode *parse_one(Lex *lx) {
    ScriptNode *node;
    lex_skip(lx);
    if (!*lx->p || *lx->p == '}') return 0;
    node = xmalloc(sizeof(*node));
    memset(node, 0, sizeof(*node));
    node->key = lex_until(lx, "={}\r\n");
    if (*lx->p == '=') {
        lx->p++;
        node->value = lex_until(lx, "{}\r\n");
    }
    lex_skip(lx);
    if (*lx->p == '{') {
        lx->p++;
        node->child = parse_nodes(lx);
        lex_skip(lx);
        if (*lx->p == '}') lx->p++;
    }
    return node;
}

static ScriptNode *parse_nodes(Lex *lx) {
    ScriptNode *head = 0, *tail = 0;
    for (;;) {
        ScriptNode *node;
        lex_skip(lx);
        if (!*lx->p || *lx->p == '}') break;
        node = parse_one(lx);
        if (!node) break;
        if (!node->key[0] && !node->value && !node->child) {
            /* a node with nothing (a block opened without a name): step over the character it stopped on, never over
               the text's end (a script ending inside such a block read past its zero) */
            if (*lx->p) lx->p++;
            script_free(node);
            continue;
        }
        if (tail) tail->next = node;
        else head = node;
        tail = node;
    }
    return head;
}

ScriptNode *script_parse(const char *text) {
    Lex lx;
    ScriptNode *head = 0, *tail = 0;
    lx.p = text;
    for (;;) {
        ScriptNode *part = parse_nodes(&lx);
        if (part) {
            if (tail) tail->next = part;
            else head = part;
            tail = part;
            while (tail->next) tail = tail->next;
        }
        if (!*lx.p) break;
        lx.p++;
    }
    return head;
}

void script_free(ScriptNode *node) {
    while (node) {
        ScriptNode *next = node->next;
        script_free(node->child);
        free(node->key);
        free(node->value);
        free(node);
        node = next;
    }
}
