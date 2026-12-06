/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "audio.h"

#include "common.h"
#include "fsutil.h"
#include "mas.h"
#include "modfs.h"
#include "plat.h"
#include "sndfmt.h"
#include "third_party/dr_mp3.h"

#include <math.h>
#include <strings.h>
#include <zlib.h>

#define BLOCK 512
#define RING 32768
#define FEED 1152
/* Voices glide to new pitch and volume over this time constant, s: the game updates them once per drawn frame,
   which can be 50 ms apart, and jumping at each update would step audibly. */
#define GLIDE_TIME 0.025f

struct AudioSample {
    Pcm pcm;
    int group;
    char path[PATH_CAP];
};

typedef struct Voice {
    AudioSample *s;
    uint64_t pos;    /* frames, 32.32 fixed point */
    uint64_t step, step_to;
    float vol, pan;
    float gl, gr;    /* gains reached at the end of the last block */
    int bus, loop, active, stopping, fresh, gen;
} Voice;

typedef struct Source {
    int fd;
    int64_t base, size, pos, file_pos;
    uint8_t *mem;
} Source;

/* state: 0 idle, 1 requested (feeder opening), 2 playing. Ring counters only grow: wr by the feeder, rd by the mixer. */
typedef struct Stream {
    char req_path[PATH_CAP];
    int req_loop, req_seq;
    int seq, loop, open;
    Source src;
    drmp3 mp3;
    /* A PCM .wav streamed as it is (8 or 16 bits, mono or stereo): the music list and the spotter's loose files take
       the .wav files with the .mp3 ones (spec_son 8, 10.2). */
    int wav, wav_ch, wav_bits;
    int64_t wav_start, wav_end;
    int16_t ring[RING * 2];
    volatile unsigned rd, wr;
    volatile int eof, state;
    int rate;
    float frac, vol, cur;
    int bus, paused;
} Stream;

static Voice g_voice[AUDIO_VOICES];
static Stream g_stream[AUDIO_STREAMS];
/* The samples read, one per file: as many as the field's vehicles name (grown as they come). */
static AudioSample **g_cache;
static int g_cache_count, g_cache_cap;
static float g_bus_vol[AUDIO_BUSES] = {1, 1, 1, 1, 1, 1, 1};
static int g_bus_paused[AUDIO_BUSES];
static ThreadMutex g_mutex = {-1};
static Thread g_mix_thread = {-1};
static Thread g_feed_thread = {-1};
static volatile int g_quit;
static int g_open; /* the system's output is open (plat_audio_open) */
static int g_gen = 1;
static float g_glide = 1.0f;

static void lock(void) {
    thread_mutex_lock(&g_mutex);
}

static void unlock(void) {
    thread_mutex_unlock(&g_mutex);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static void mix_voice(Voice *v, float *out) {
    const Pcm *p = &v->s->pcm;
    const int16_t *d = p->data;
    int ch = p->channels;
    uint32_t end_frame = (uint32_t)(v->loop ? p->loop_end : p->frames);
    uint64_t end = (uint64_t)end_frame << 32;
    uint64_t span = (uint64_t)(p->loop_end - p->loop_start) << 32;
    uint64_t pos = v->pos;
    float g = v->stopping || g_bus_paused[v->bus] ? 0.0f : v->vol * g_bus_vol[v->bus];
    float right = 0.5f + 0.3f * v->pan;
    float tl = g * (1.0f - right);
    float tr = g * right;
    float gl, gr, dl, dr, el, er;
    double s0 = (double)v->step, s1 = s0;
    int64_t step, dstep;
    int i;
    if (v->fresh) {
        if (!v->loop) {
            v->gl = tl;
            v->gr = tr;
        }
        v->fresh = 0;
    }
    gl = v->gl;
    gr = v->gr;
    if (g_bus_paused[v->bus] && gl == 0 && gr == 0 && !v->stopping) {
        return;
    }
    /* Stops and pauses reach silence within the block; everything else glides. */
    if (v->stopping || g_bus_paused[v->bus]) {
        el = tl;
        er = tr;
    } else {
        el = gl + (tl - gl) * g_glide;
        er = gr + (tr - gr) * g_glide;
        if (fabsf(el - tl) < 1e-5f) el = tl;
        if (fabsf(er - tr) < 1e-5f) er = tr;
    }
    dl = (el - gl) / BLOCK;
    dr = (er - gr) / BLOCK;
    if (v->step != v->step_to) {
        s1 = s0 + ((double)v->step_to - s0) * g_glide;
        if (fabs(s1 - (double)v->step_to) < 65536.0) s1 = (double)v->step_to;
    }
    step = (int64_t)s0;
    dstep = ((int64_t)s1 - step) / BLOCK;
    for (i = 0; i < BLOCK; i++) {
        uint32_t idx = (uint32_t)(pos >> 32);
        uint32_t nx = idx + 1;
        float f = (float)(uint32_t)pos * (1.0f / 4294967296.0f);
        gl += dl;
        gr += dr;
        if (nx >= end_frame) nx = v->loop ? (uint32_t)p->loop_start : idx;
        if (ch == 1) {
            float a = d[idx];
            float s = a + ((float)d[nx] - a) * f;
            out[i * 2] += s * gl;
            out[i * 2 + 1] += s * gr;
        } else {
            float a = d[idx * 2], b = d[idx * 2 + 1];
            out[i * 2] += (a + ((float)d[nx * 2] - a) * f) * gl;
            out[i * 2 + 1] += (b + ((float)d[nx * 2 + 1] - b) * f) * gr;
        }
        pos += (uint64_t)step;
        step += dstep;
        if (pos >= end) {
            if (!v->loop || span == 0) {
                v->active = 0;
                break;
            }
            while (pos >= end) pos -= span;
        }
    }
    v->pos = pos;
    v->step = s1 == (double)v->step_to ? v->step_to : (uint64_t)s1;
    v->gl = el;
    v->gr = er;
    if (v->stopping) v->active = 0;
}

static void mix_stream(Stream *st, float *out) {
    float target = st->paused || g_bus_paused[st->bus] ? 0.0f : st->vol * g_bus_vol[st->bus];
    float g = st->cur;
    float dg = (target - g) / BLOCK;
    float step = (float)st->rate / AUDIO_RATE;
    unsigned rd = st->rd;
    int i;
    if (st->paused && g == 0) return;
    for (i = 0; i < BLOCK; i++) {
        unsigned avail = st->wr - rd;
        unsigned a, b;
        float l, r;
        if (avail < 2 || avail > RING) {
            if (st->eof) st->state = 0;
            break;
        }
        a = (rd & (RING - 1)) * 2;
        b = ((rd + 1) & (RING - 1)) * 2;
        l = st->ring[a] + (st->ring[b] - st->ring[a]) * st->frac;
        r = st->ring[a + 1] + (st->ring[b + 1] - st->ring[a + 1]) * st->frac;
        g += dg;
        out[i * 2] += l * g;
        out[i * 2 + 1] += r * g;
        if (target > 0 || g > 0) {
            st->frac += step;
            while (st->frac >= 1.0f) {
                st->frac -= 1.0f;
                rd++;
            }
        }
    }
    st->rd = rd;
    st->cur = target;
}

static float soft_clip(float x) {
    float a = fabsf(x);
    if (a <= 0.75f) return x;
    a = 0.75f + 0.25f * tanhf((a - 0.75f) * 4.0f);
    return x < 0 ? -a : a;
}

/* The mixer's cost for the "prof sound:" line (audio_prof_line): blocks mixed, their time, the voices and streams they
   held, the loudest sample; and the test recording (audio_test_record): the blocks as they go to the output. */
static struct {
    unsigned blocks, voices, streams, top_voices;
    uint64_t us;
    float peak;
} g_mixp;
static int16_t *g_rec;
static size_t g_rec_len, g_rec_cap;
static char g_rec_path[PATH_CAP];

static void mix_block(int16_t *out) {
    float acc[BLOCK * 2];
    uint64_t t0 = thread_now_us();
    unsigned nv = 0, ns = 0;
    int i;
    memset(acc, 0, sizeof(acc));
    lock();
    for (i = 0; i < AUDIO_VOICES; i++) {
        if (g_voice[i].active) {
            mix_voice(&g_voice[i], acc);
            nv++;
        }
    }
    for (i = 0; i < AUDIO_STREAMS; i++) {
        if (g_stream[i].state == 2) {
            mix_stream(&g_stream[i], acc);
            ns++;
        }
    }
    for (i = 0; i < BLOCK * 2; i++) {
        float s = soft_clip(acc[i] * (1.0f / 32768.0f));
        out[i] = (int16_t)(s * 32767.0f);
        if (fabsf(s) > g_mixp.peak) g_mixp.peak = fabsf(s);
    }
    g_mixp.blocks++;
    g_mixp.voices += nv;
    g_mixp.streams += ns;
    if (nv > g_mixp.top_voices) g_mixp.top_voices = nv;
    g_mixp.us += thread_now_us() - t0;
    if (g_rec && g_rec_len + BLOCK * 2 <= g_rec_cap) {
        memcpy(g_rec + g_rec_len, out, sizeof(int16_t) * BLOCK * 2);
        g_rec_len += BLOCK * 2;
    }
    unlock();
}

void audio_prof_line(char *out, size_t cap) {
    unsigned b;
    lock();
    b = g_mixp.blocks ? g_mixp.blocks : 1;
    snprintf(out, cap, "prof sound: mixer %u blocks of %d frames, %.3f ms a block (%.1f voices, %.1f streams; most voices %u), peak %.3f",
             g_mixp.blocks, BLOCK, (float)g_mixp.us / 1000.0f / (float)b, (float)g_mixp.voices / (float)b, (float)g_mixp.streams / (float)b,
             g_mixp.top_voices, g_mixp.peak);
    memset(&g_mixp, 0, sizeof(g_mixp));
    unlock();
}

void audio_test_record(const char *path, float seconds) {
    size_t cap = (size_t)(seconds * AUDIO_RATE) * 2;
    int16_t *buf = cap ? malloc(cap * sizeof(int16_t)) : 0;
    lock();
    free(g_rec);
    g_rec = buf;
    g_rec_cap = buf ? cap : 0;
    g_rec_len = 0;
    str_copy(g_rec_path, sizeof(g_rec_path), path ? path : "");
    unlock();
}

/* The recording goes to its file (16-bit stereo WAV at the mixer's rate) once full, or at the shutdown. */
static void record_write(void) {
    uint8_t h[44];
    uint32_t bytes, rate = AUDIO_RATE;
    int fd;
    if (!g_rec || !g_rec_len || !g_rec_path[0]) return;
    bytes = (uint32_t)(g_rec_len * sizeof(int16_t));
    memcpy(h, "RIFF", 4);
    h[4] = (uint8_t)(bytes + 36); h[5] = (uint8_t)((bytes + 36) >> 8); h[6] = (uint8_t)((bytes + 36) >> 16); h[7] = (uint8_t)((bytes + 36) >> 24);
    memcpy(h + 8, "WAVEfmt ", 8);
    h[16] = 16; h[17] = h[18] = h[19] = 0;
    h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0;
    h[24] = (uint8_t)rate; h[25] = (uint8_t)(rate >> 8); h[26] = (uint8_t)(rate >> 16); h[27] = (uint8_t)(rate >> 24);
    rate *= 4;
    h[28] = (uint8_t)rate; h[29] = (uint8_t)(rate >> 8); h[30] = (uint8_t)(rate >> 16); h[31] = (uint8_t)(rate >> 24);
    h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4);
    h[40] = (uint8_t)bytes; h[41] = (uint8_t)(bytes >> 8); h[42] = (uint8_t)(bytes >> 16); h[43] = (uint8_t)(bytes >> 24);
    fd = plat_open(g_rec_path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd >= 0) {
        plat_write(fd, h, sizeof(h));
        plat_write(fd, g_rec, bytes);
        plat_close(fd);
    }
    g_rec_len = 0;
    g_rec_path[0] = 0;
}

int audio_test_record_done(void) {
    int full;
    lock();
    full = g_rec && g_rec_cap && g_rec_len + BLOCK * 2 > g_rec_cap;
    unlock();
    if (full) {
        record_write();
        lock();
        free(g_rec);
        g_rec = 0;
        g_rec_cap = 0;
        unlock();
    }
    return full;
}

/* The mixer's thread: a block mixed while the system plays the one before (plat_audio_write waits for it). */
static void mix_main(void *arg) {
    static int16_t buf[2][BLOCK * 2];
    int cur = 0;
    (void)arg;
    while (!g_quit) {
        mix_block(buf[cur]);
        plat_audio_write(buf[cur]);
        cur ^= 1;
    }
}

/* ---- MP3 sources ---- */

static size_t src_read(void *user, void *out, size_t n) {
    Source *s = user;
    int got;
    if (s->pos >= s->size) return 0;
    if ((int64_t)n > s->size - s->pos) n = (size_t)(s->size - s->pos);
    if (s->mem) {
        memcpy(out, s->mem + s->pos, n);
        s->pos += (int64_t)n;
        return n;
    }
    if (s->file_pos != s->base + s->pos) {
        plat_seek(s->fd, s->base + s->pos, PLAT_SEEK_SET);
    }
    got = plat_read(s->fd, out, (size_t)n);
    if (got < 0) got = 0;
    s->pos += got;
    s->file_pos = s->base + s->pos;
    return (size_t)got;
}

static drmp3_bool32 src_seek(void *user, int offset, drmp3_seek_origin origin) {
    Source *s = user;
    int64_t p = origin == DRMP3_SEEK_SET ? offset : origin == DRMP3_SEEK_END ? s->size + offset : s->pos + offset;
    if (p < 0 || p > s->size) return DRMP3_FALSE;
    s->pos = p;
    return DRMP3_TRUE;
}

static drmp3_bool32 src_tell(void *user, drmp3_int64 *cursor) {
    *cursor = ((Source *)user)->pos;
    return DRMP3_TRUE;
}

static void src_close(Source *s) {
    if (s->fd >= 0) plat_close(s->fd);
    free(s->mem);
    memset(s, 0, sizeof(*s));
    s->fd = -1;
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* MAS directory: count at byte 20, 256-byte records from 0x20 (name, raw size at 0xF0, stored size at 0xF4);
   member data follows the directory back to back. Stored members are read in place. */
static int src_open_mas(Source *s, const char *archive, const char *member) {
    uint8_t head[24];
    uint8_t *dir;
    uint32_t count, i;
    int64_t offset;
    s->fd = plat_open(archive, PLAT_O_READ);
    if (s->fd < 0) return 0;
    if (plat_read(s->fd, head, 24) != 24) return 0;
    count = le32(head + 20);
    if (count == 0 || count > 65536) return 0;
    dir = malloc((size_t)count * 0x100);
    if (!dir) return 0;
    plat_seek(s->fd, 0x20, PLAT_SEEK_SET);
    if (plat_read(s->fd, dir, (size_t)count * 0x100) != (int)(count * 0x100)) {
        free(dir);
        return 0;
    }
    offset = 0x20 + (int64_t)count * 0x100 - 4;
    for (i = 0; i < count; i++) {
        const uint8_t *rec = dir + (size_t)i * 0x100;
        char name[120];
        uint32_t raw = le32(rec + 0xF0), stored = le32(rec + 0xF4);
        /* The member's whole name, compared as the game's _stricmp (mas.h). */
        mas_member_name(rec, name, sizeof(name), 0);
        if (strcasecmp(name, member) == 0) {
            free(dir);
            if (raw == stored || raw == 0) {
                s->base = offset;
                s->size = stored;
                s->file_pos = -1;
                return 1;
            } else {
                uint8_t *packed = malloc(stored);
                uLongf out_len = raw;
                int ok;
                if (!packed) return 0;
                s->mem = malloc(raw);
                plat_seek(s->fd, offset, PLAT_SEEK_SET);
                ok = s->mem && plat_read(s->fd, packed, stored) == (int)stored &&
                     uncompress(s->mem, &out_len, packed, stored) == Z_OK;
                free(packed);
                plat_close(s->fd);
                s->fd = -1;
                s->size = (int64_t)out_len;
                return ok;
            }
        }
        offset += stored;
    }
    free(dir);
    return 0;
}

static int src_open(Source *s, const char *path) {
    const char *bar = strchr(path, '|');
    memset(s, 0, sizeof(*s));
    s->fd = -1;
    if (bar) {
        char archive[256];
        size_t n = (size_t)(bar - path);
        if (n >= sizeof(archive)) return 0;
        memcpy(archive, path, n);
        archive[n] = 0;
        if (src_open_mas(s, archive, bar + 1)) return 1;
        src_close(s);
        return 0;
    }
    s->fd = plat_open(path, PLAT_O_READ);
    if (s->fd < 0) return 0;
    s->size = plat_seek(s->fd, 0, PLAT_SEEK_END);
    s->file_pos = -1;
    if (s->size <= 0) {
        src_close(s);
        return 0;
    }
    return 1;
}

static void stream_close(Stream *st) {
    if (st->open && !st->wav) drmp3_uninit(&st->mp3);
    st->open = 0;
    src_close(&st->src);
}

/* The chunks of a RIFF WAVE file: its PCM format (1), 8 or 16 bits, 1 or 2 channels, and its data. 0 another file. */
static int wav_open(Stream *st) {
    uint8_t h[12], c[8], f[16];
    int fmt = 0;
    st->wav = 0;
    if (src_read(&st->src, h, 12) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0) return 0;
    while (src_read(&st->src, c, 8) == 8) {
        uint32_t n = le32(c + 4);
        if (memcmp(c, "fmt ", 4) == 0 && n >= 16) {
            if (src_read(&st->src, f, 16) != 16) return 0;
            if ((f[0] | (f[1] << 8)) != 1) return 0;
            st->wav_ch = f[2] | (f[3] << 8);
            st->rate = (int)le32(f + 4);
            st->wav_bits = f[14] | (f[15] << 8);
            if ((st->wav_ch != 1 && st->wav_ch != 2) || (st->wav_bits != 8 && st->wav_bits != 16) || st->rate <= 0) return 0;
            fmt = 1;
            if (n > 16 && !src_seek(&st->src, (int)(n - 16 + (n & 1)), DRMP3_SEEK_CUR)) return 0;
        } else if (memcmp(c, "data", 4) == 0) {
            if (!fmt) return 0;
            st->wav_start = st->src.pos;
            st->wav_end = st->wav_start + n > st->src.size ? st->src.size : st->wav_start + n;
            st->wav = 1;
            return 1;
        } else if (!src_seek(&st->src, (int)(n + (n & 1)), DRMP3_SEEK_CUR)) {
            return 0;
        }
    }
    return 0;
}

/* Up to max frames of the .wav as 16-bit pairs (out: max * channels values); 0 at its end. */
static unsigned wav_read(Stream *st, int16_t *out, unsigned max) {
    static uint8_t raw[FEED * 4];
    int bytes = st->wav_ch * (st->wav_bits / 8);
    int64_t left = (st->wav_end - st->src.pos) / bytes;
    unsigned n = left < (int64_t)max ? (unsigned)(left > 0 ? left : 0) : max, i;
    size_t got;
    if (n == 0) return 0;
    got = src_read(&st->src, raw, (size_t)n * (size_t)bytes) / (size_t)bytes;
    for (i = 0; i < (unsigned)got * (unsigned)st->wav_ch; i++) {
        out[i] = st->wav_bits == 16 ? (int16_t)(raw[2 * i] | (raw[2 * i + 1] << 8)) : (int16_t)(((int)raw[i] - 128) << 8);
    }
    return (unsigned)got;
}

/* Returns 1 when it did any work. */
static int feed_stream(Stream *st) {
    static int16_t tmp[FEED * 2];
    char path[PATH_CAP];
    int loop = 0, take = 0, seq = 0;
    lock();
    if (st->req_seq != st->seq) {
        str_copy(path, sizeof(path), st->req_path);
        loop = st->req_loop;
        seq = st->seq = st->req_seq;
        st->rd = st->wr = 0;
        st->eof = 0;
        st->frac = 0;
        take = 1;
    }
    unlock();
    if (take) {
        int ok;
        stream_close(st);
        ok = path[0] && src_open(&st->src, path);
        if (ok) {
            size_t n = strlen(path);
            st->wav = 0;
            if (n > 4 && strcasecmp(path + n - 4, ".wav") == 0) ok = wav_open(st);
            else ok = drmp3_init(&st->mp3, src_read, src_seek, src_tell, 0, &st->src, 0);
        }
        if (!ok) src_close(&st->src);
        lock();
        if (st->seq == seq && st->req_seq == seq) {
            if (ok) {
                st->open = 1;
                st->loop = loop;
                if (!st->wav) st->rate = (int)st->mp3.sampleRate;
                st->cur = 0;
                st->state = 2;
            } else {
                st->state = 0;
            }
        } else if (ok) {
            st->open = 1;
        }
        unlock();
        return 1;
    }
    if (st->open && !st->eof) {
        unsigned space = RING - (st->wr - st->rd);
        drmp3_uint64 got;
        unsigned i, w;
        int ch = st->wav ? st->wav_ch : (int)st->mp3.channels;
        if (space < FEED + 4) return 0;
        got = st->wav ? wav_read(st, tmp, FEED) : drmp3_read_pcm_frames_s16(&st->mp3, FEED, tmp);
        if (got == 0) {
            if (st->wav && st->loop && st->src.pos > st->wav_start && src_seek(&st->src, (int)st->wav_start, DRMP3_SEEK_SET)) return 1;
            if (!st->wav && st->loop && st->mp3.currentPCMFrame > 0 && drmp3_seek_to_pcm_frame(&st->mp3, 0)) return 1;
            st->eof = 1;
            stream_close(st);
            return 1;
        }
        w = st->wr;
        for (i = 0; i < (unsigned)got; i++) {
            unsigned at = ((w + i) & (RING - 1)) * 2;
            st->ring[at] = tmp[i * ch];
            st->ring[at + 1] = tmp[i * ch + (ch > 1)];
        }
        __sync_synchronize();
        st->wr = w + (unsigned)got;
        return 1;
    }
    return 0;
}

static void feed_main(void *arg) {
    (void)arg;
    while (!g_quit) {
        int i, busy = 0;
        for (i = 0; i < AUDIO_STREAMS; i++) busy |= feed_stream(&g_stream[i]);
        if (!busy) thread_sleep_us(4000);
    }
}

int audio_init(void) {
    int i;
    if (g_open) return 1;
    memset(g_voice, 0, sizeof(g_voice));
    for (i = 0; i < AUDIO_STREAMS; i++) {
        memset(&g_stream[i], 0, sizeof(g_stream[i]));
        g_stream[i].src.fd = -1;
    }
    g_glide = 1.0f - expf(-(float)BLOCK / (AUDIO_RATE * GLIDE_TIME));
    thread_mutex_create(&g_mutex, "rfv_audio");
    if (!plat_audio_open(AUDIO_RATE, BLOCK)) {
        return 0;
    }
    g_open = 1;
    g_quit = 0;
    /* The mixer above everything (it must never miss a block), the streams' decoding just below it; both where the
       system puts them. */
    thread_create_prio(&g_mix_thread, "rfv_mix", mix_main, 0, THREAD_CORE_SYSTEM, 0x8000, THREAD_PRIO_SOUND_OUT);
    thread_create_prio(&g_feed_thread, "rfv_feed", feed_main, 0, THREAD_CORE_SYSTEM, 0x20000, THREAD_PRIO_SOUND_FEED);
    return g_mix_thread.id >= 0;
}

void audio_shutdown(void) {
    int i;
    if (!g_open) return;
    g_quit = 1;
    thread_join(&g_mix_thread);
    thread_join(&g_feed_thread);
    plat_audio_close();
    g_open = 0;
    for (i = 0; i < AUDIO_STREAMS; i++) stream_close(&g_stream[i]);
    for (i = 0; i < AUDIO_GROUPS; i++) audio_free_group(i);
    thread_mutex_free(&g_mutex);
}

static int decode_mp3(const uint8_t *data, size_t size, Pcm *out) {
    drmp3_config cfg;
    drmp3_uint64 frames = 0;
    int16_t *pcm = drmp3_open_memory_and_read_pcm_frames_s16(data, size, &cfg, &frames, 0);
    memset(out, 0, sizeof(*out));
    if (!pcm || frames == 0 || cfg.channels < 1 || cfg.channels > 2) {
        free(pcm);
        return 0;
    }
    out->data = pcm;
    out->frames = (int)frames;
    out->channels = (int)cfg.channels;
    out->rate = (int)cfg.sampleRate;
    out->loop_end = out->frames;
    return 1;
}

/* Port tool (log.txt, through sound.c): samples loaded and refused since the last audio_load_stats, the bytes of the
   loaded ones, the last one refused and why. */
static struct {
    unsigned ok, failed, kib;
    char name[64];
    const char *why;
} g_ld;

static void load_failed(const char *path, const char *why) {
    const char *b = path, *p;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\') b = p + 1;
    }
    g_ld.failed++;
    str_copy(g_ld.name, sizeof(g_ld.name), b);
    g_ld.why = why;
}

void audio_load_stats(unsigned *ok, unsigned *failed, unsigned *kib, const char **name, const char **why) {
    if (ok) *ok = g_ld.ok;
    if (failed) *failed = g_ld.failed;
    if (kib) *kib = g_ld.kib;
    if (name) *name = g_ld.name;
    if (why) *why = g_ld.why ? g_ld.why : "";
    g_ld.ok = g_ld.failed = g_ld.kib = 0;
    g_ld.name[0] = 0;
    g_ld.why = 0;
}

static int16_t clamp_s16(int v) {
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

/* A plain PCM (or float) WAV read straight into its final buffer, a slice of the file at a time (port memory measure).
   Before, the whole file and its decoded copy were held together, and a stereo file kept as mono was decoded in
   stereo first: 12 MiB for the longest engine loop of RallyWorld (a 6 MiB file), which a heap left full by a heavy
   track refused, in silence: no engine sound. Now the peak is the sample kept (3 MiB for that one). The same samples
   as wav_decode and the mono fold give. Returns 1 done, 0 another kind of file (the caller decodes it whole), -1
   unreadable or no memory. */
static int wav_stream(const char *path, int mono, Pcm *out) {
    uint8_t head[64], *slice;
    uint32_t data_at = 0, data_len = 0, at = 12, file_size;
    unsigned tag = 0, ch = 0, bits = 0, bytes, rate = 0;
    int loop_start = -1, loop_end = -1, have_fmt = 0, fold, rc = -1;
    size_t frames, done = 0, per, slice_frames;
    int fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return -1;
    memset(out, 0, sizeof(*out));
    file_size = (uint32_t)plat_seek(fd, 0, PLAT_SEEK_END);
    if (plat_pread(fd, head, 12, 0) != 12 || memcmp(head, "RIFF", 4) != 0 || memcmp(head + 8, "WAVE", 4) != 0) {
        plat_close(fd);
        return 0;
    }
    while (at + 8 <= file_size && plat_pread(fd, head, 8, at) == 8) {
        uint32_t len = le32(head + 4), avail = file_size - (at + 8);
        if (len > avail) len = avail;
        if (memcmp(head, "fmt ", 4) == 0 && len >= 16) {
            uint8_t f[40];
            uint32_t n = len < sizeof(f) ? len : (uint32_t)sizeof(f);
            if (plat_pread(fd, f, n, at + 8) != (int)n) break;
            tag = f[0] | (f[1] << 8);
            ch = f[2] | (f[3] << 8);
            rate = le32(f + 4);
            bits = f[14] | (f[15] << 8);
            if (tag == 0xFFFE && n >= 26) tag = f[24] | (f[25] << 8);
            have_fmt = 1;
        } else if (memcmp(head, "data", 4) == 0) {
            data_at = at + 8;
            data_len = len;
        } else if (memcmp(head, "smpl", 4) == 0 && len >= 52) {
            uint8_t sm[52];
            if (plat_pread(fd, sm, 52, at + 8) == 52 && le32(sm + 28) > 0) {
                loop_start = (int)le32(sm + 44);
                loop_end = (int)le32(sm + 48) + 1;
            }
        }
        at += 8 + len + (len & 1);
    }
    if (!have_fmt || !data_at || ch < 1 || ch > 2 || rate < 1000 || rate > 192000 ||
        !((tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (tag == 3 && bits == 32))) {
        plat_close(fd);
        return 0;
    }
    bytes = bits / 8;
    per = (size_t)bytes * ch;
    frames = data_len / per;
    fold = mono && ch == 2;
    if (!frames) {
        plat_close(fd);
        return 0;
    }
    slice_frames = 32768u / per;
    slice = malloc(slice_frames * per);
    out->data = slice ? malloc(frames * (fold ? 1u : ch) * sizeof(int16_t)) : 0;
    if (out->data) {
        int16_t *dst = out->data;
        rc = 1;
        while (done < frames) {
            size_t n = frames - done < slice_frames ? frames - done : slice_frames, k;
            if (plat_pread(fd, slice, (size_t)(n * per), (uint64_t)data_at + (uint64_t)(done * per)) != (int)(n * per)) {
                rc = -1;
                break;
            }
            for (k = 0; k < n; k++) {
                int v[2] = {0, 0};
                unsigned c;
                for (c = 0; c < ch; c++) {
                    const uint8_t *s = slice + k * per + (size_t)c * bytes;
                    if (tag == 3) {
                        float f;
                        uint32_t u = le32(s);
                        memcpy(&f, &u, 4);
                        v[c] = clamp_s16((int)(f * 32767.0f));
                    } else if (bytes == 1) {
                        v[c] = (int16_t)(((int)s[0] - 128) << 8);
                    } else {
                        v[c] = (int16_t)(s[bytes - 2] | (s[bytes - 1] << 8));
                    }
                }
                if (fold) {
                    *dst++ = (int16_t)((v[0] + v[1]) / 2);
                } else {
                    *dst++ = (int16_t)v[0];
                    if (ch == 2) *dst++ = (int16_t)v[1];
                }
            }
            done += n;
        }
    }
    free(slice);
    plat_close(fd);
    if (rc != 1) {
        free(out->data);
        memset(out, 0, sizeof(*out));
        return -1;
    }
    out->frames = (int)frames;
    out->channels = fold ? 1 : (int)ch;
    out->rate = (int)rate;
    out->loop_start = 0;
    out->loop_end = out->frames;
    if (loop_start >= 0 && loop_end > loop_start + 16 && loop_end <= out->frames) {
        out->loop_start = loop_start;
        out->loop_end = loop_end;
    }
    return 1;
}

int audio_probe(const char *path, char *why, size_t cap) {
    static uint8_t head[65536];
    size_t n = modfs_peek(path, head, sizeof(head)), len = strlen(path), at = 12;
    unsigned tag = 0, ch = 0, bits = 0, rate = 0, align = 0;
    int have_fmt = 0, have_data = 0;
    if (!n) {
        snprintf(why, cap, "not read");
        return 0;
    }
    if (len > 4 && strcasecmp(path + len - 4, ".mp3") == 0) {
        if ((n >= 3 && memcmp(head, "ID3", 3) == 0) || (n >= 2 && head[0] == 0xFF && (head[1] & 0xE0) == 0xE0)) return 1;
        snprintf(why, cap, "not an MP3 (no ID3 tag, no MPEG frame at its start)");
        return 0;
    }
    if (n < 12 || memcmp(head, "RIFF", 4) != 0 || memcmp(head + 8, "WAVE", 4) != 0) {
        snprintf(why, cap, "not a RIFF WAVE file");
        return 0;
    }
    while (at + 8 <= n && !(have_fmt && have_data)) {
        uint32_t clen = le32(head + at + 4);
        if (memcmp(head + at, "fmt ", 4) == 0 && clen >= 16 && at + 8 + 16 <= n) {
            const uint8_t *f = head + at + 8;
            tag = f[0] | (f[1] << 8);
            ch = f[2] | (f[3] << 8);
            rate = le32(f + 4);
            align = f[12] | (f[13] << 8);
            bits = f[14] | (f[15] << 8);
            if (tag == 0xFFFE && clen >= 26 && at + 8 + 26 <= n) tag = f[24] | (f[25] << 8);
            have_fmt = 1;
        } else if (memcmp(head + at, "data", 4) == 0) {
            have_data = clen > 0;
        }
        at += 8 + (size_t)clen + (clen & 1);
    }
    if (!have_fmt) {
        snprintf(why, cap, "no fmt chunk before its data");
        return 0;
    }
    /* wav_stream's formats, then wav_decode's (sndfmt.c). */
    if (ch < 1 || ch > 2 || rate < 1000 || rate > 192000) {
        snprintf(why, cap, "%u channels at %u Hz", ch, rate);
        return 0;
    }
    if ((tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (tag == 3 && bits == 32) || ((tag == 0x11 || tag == 2) && bits == 4 && align))
        return 1;
    snprintf(why, cap, "format tag 0x%X, %u bits", tag, bits);
    return 0;
}

AudioSample *audio_sample(const char *path, int group) {
    AudioSample *s;
    uint8_t *data = 0;
    size_t size = 0;
    size_t len;
    int i, ok;
    if (!path || !path[0]) return 0;
    for (i = 0; i < g_cache_count; i++) {
        if (strcasecmp(g_cache[i]->path, path) == 0) return g_cache[i];
    }
    if (g_cache_count >= g_cache_cap) {
        int cap = g_cache_cap ? 2 * g_cache_cap : 256;
        AudioSample **grown = realloc(g_cache, (size_t)cap * sizeof(*grown));
        if (!grown) {
            load_failed(path, "sample list full");
            return 0;
        }
        g_cache = grown;
        g_cache_cap = cap;
    }
    s = calloc(1, sizeof(*s));
    if (!s) {
        load_failed(path, "no memory");
        return 0;
    }
    len = strlen(path);
    ok = len > 4 && strcasecmp(path + len - 4, ".mp3") == 0 ? 0 : wav_stream(path, (group & AUDIO_MONO) != 0, &s->pcm);
    if (ok < 0) {
        free(s);
        load_failed(path, "not read, or no memory for it");
        return 0;
    }
    if (!ok) {
        /* An MP3, or a compressed WAV (ADPCM): decoded from the whole file. */
        if (!read_file(path, &data, &size)) {
            free(s);
            load_failed(path, "not read, or no memory for its file");
            return 0;
        }
        if (len > 4 && strcasecmp(path + len - 4, ".mp3") == 0) ok = decode_mp3(data, size, &s->pcm);
        else ok = wav_decode(data, size, &s->pcm);
        free(data);
        if (!ok) {
            free(s);
            load_failed(path, "not decoded (format, or no memory)");
            return 0;
        }
    }
    g_ld.ok++;
    g_ld.kib += (unsigned)((size_t)s->pcm.frames * (size_t)s->pcm.channels * sizeof(int16_t) / 1024u);
    if ((group & AUDIO_MONO) && s->pcm.channels == 2) {
        int16_t *d = s->pcm.data;
        int16_t *mono;
        for (i = 0; i < s->pcm.frames; i++) d[i] = (int16_t)(((int)d[i * 2] + (int)d[i * 2 + 1]) / 2);
        mono = realloc(d, (size_t)s->pcm.frames * sizeof(int16_t));
        s->pcm.data = mono ? mono : d;
        s->pcm.channels = 1;
    }
    s->group = group & 0xFF;
    str_copy(s->path, sizeof(s->path), path);
    g_cache[g_cache_count++] = s;
    return s;
}

void audio_free_group(int group) {
    int i, kept = 0;
    lock();
    for (i = 0; i < AUDIO_VOICES; i++) {
        if (g_voice[i].active && g_voice[i].s->group == group) g_voice[i].active = 0;
    }
    unlock();
    for (i = 0; i < g_cache_count; i++) {
        if (g_cache[i]->group == group) {
            pcm_free(&g_cache[i]->pcm);
            free(g_cache[i]);
        } else {
            g_cache[kept++] = g_cache[i];
        }
    }
    g_cache_count = kept;
}

float audio_sample_seconds(const AudioSample *s) {
    return s && s->pcm.rate ? (float)s->pcm.frames / (float)s->pcm.rate : 0.0f;
}

static uint64_t step_for(const AudioSample *s, float pitch) {
    /* The game holds a voice's pitch to 1/64 .. 64 (spec_son 2.3). */
    double r = (double)s->pcm.rate / AUDIO_RATE * clampf(pitch, 1.0f / 64.0f, 64.0f);
    return (uint64_t)(r * 4294967296.0);
}

static Voice *voice_of(int handle) {
    int i = handle & 0xFF;
    if (handle < 0 || i >= AUDIO_VOICES) return 0;
    if (!g_voice[i].active || g_voice[i].stopping || g_voice[i].gen != (handle >> 8)) return 0;
    return &g_voice[i];
}

int audio_play(AudioSample *s, int bus, float volume, float pan, float pitch, int loop) {
    int i;
    Voice *v;
    if (!s || !g_open || bus < 0 || bus >= AUDIO_BUSES) return -1;
    lock();
    for (i = 0; i < AUDIO_VOICES && g_voice[i].active; i++) {
    }
    if (i == AUDIO_VOICES) {
        unlock();
        return -1;
    }
    v = &g_voice[i];
    memset(v, 0, sizeof(*v));
    v->s = s;
    v->step = v->step_to = step_for(s, pitch);
    v->vol = clampf(volume, 0.0f, 8.0f);
    v->pan = clampf(pan, -1.0f, 1.0f);
    v->bus = bus;
    v->loop = loop;
    v->fresh = 1;
    v->gen = g_gen = (g_gen + 1) & 0x7FFFFF;
    v->active = 1;
    unlock();
    return (v->gen << 8) | i;
}

void audio_set(int voice, float volume, float pan, float pitch) {
    Voice *v;
    lock();
    v = voice_of(voice);
    if (v) {
        v->vol = clampf(volume, 0.0f, 8.0f);
        v->pan = clampf(pan, -1.0f, 1.0f);
        v->step_to = step_for(v->s, pitch);
    }
    unlock();
}

void audio_seek(int voice, float share) {
    Voice *v;
    lock();
    v = voice_of(voice);
    if (v && v->s->pcm.frames > 1) {
        uint32_t lo = v->loop ? (uint32_t)v->s->pcm.loop_start : 0u;
        uint32_t hi = v->loop ? (uint32_t)v->s->pcm.loop_end : (uint32_t)v->s->pcm.frames;
        if (hi > lo + 1) v->pos = (uint64_t)(lo + (uint32_t)(clampf(share, 0.0f, 0.999f) * (float)(hi - lo))) << 32;
    }
    unlock();
}

void audio_stop(int voice) {
    Voice *v;
    lock();
    v = voice_of(voice);
    if (v) v->stopping = 1;
    unlock();
}

int audio_active(int voice) {
    int on;
    lock();
    on = voice_of(voice) != 0;
    unlock();
    return on;
}

void audio_stop_bus(int bus) {
    int i;
    lock();
    for (i = 0; i < AUDIO_VOICES; i++) {
        if (g_voice[i].active && g_voice[i].bus == bus) g_voice[i].stopping = 1;
    }
    unlock();
}

int audio_bus_voices(int bus) {
    int i, n = 0;
    lock();
    for (i = 0; i < AUDIO_VOICES; i++) {
        n += g_voice[i].active && !g_voice[i].stopping && g_voice[i].bus == bus;
    }
    unlock();
    return n;
}

void audio_bus_volume(int bus, float volume) {
    if (bus >= 0 && bus < AUDIO_BUSES) g_bus_vol[bus] = clampf(volume, 0.0f, 4.0f);
}

void audio_bus_pause(int bus, int paused) {
    if (bus >= 0 && bus < AUDIO_BUSES) g_bus_paused[bus] = paused;
}

void audio_stream_play(int stream, const char *path, int bus, float volume, int loop) {
    Stream *st;
    if (stream < 0 || stream >= AUDIO_STREAMS || !g_open) return;
    st = &g_stream[stream];
    lock();
    str_copy(st->req_path, sizeof(st->req_path), path);
    st->req_loop = loop;
    st->req_seq++;
    st->bus = bus;
    st->vol = clampf(volume, 0.0f, 4.0f);
    st->paused = 0;
    st->state = path && path[0] ? 1 : 0;
    unlock();
}

void audio_stream_volume(int stream, float volume) {
    if (stream >= 0 && stream < AUDIO_STREAMS) g_stream[stream].vol = clampf(volume, 0.0f, 4.0f);
}

void audio_stream_pause(int stream, int paused) {
    if (stream >= 0 && stream < AUDIO_STREAMS) g_stream[stream].paused = paused;
}

void audio_stream_stop(int stream) {
    audio_stream_play(stream, "", AUDIO_BUS_MUSIC, 0, 0);
}

int audio_stream_busy(int stream) {
    return stream >= 0 && stream < AUDIO_STREAMS && g_stream[stream].state != 0;
}

int audio_stream_paused(int stream) {
    return stream >= 0 && stream < AUDIO_STREAMS && g_stream[stream].paused;
}

/* A fed stream is a stream the feeder never opens: nothing is requested of it (req_seq = seq), its ring written here.
   Only AUDIO_STREAM_MOVIE is fed, so no MP3 of the feeder's can be open on it. */
int audio_stream_feed(int stream, int bus, float volume, int rate) {
    Stream *st;
    if (stream != AUDIO_STREAM_MOVIE || !g_open || rate <= 0) return 0;
    st = &g_stream[stream];
    lock();
    st->req_path[0] = 0;
    st->seq = st->req_seq;
    st->rd = st->wr = 0;
    st->eof = 0;
    st->frac = 0;
    st->rate = rate;
    st->bus = bus;
    st->vol = clampf(volume, 0.0f, 4.0f);
    st->cur = 0;
    st->paused = 0;
    st->loop = 0;
    st->state = 2;
    unlock();
    return 1;
}

int audio_stream_push(int stream, const int16_t *frames, int count) {
    Stream *st;
    unsigned w, space, i, n;
    if (stream != AUDIO_STREAM_MOVIE || count <= 0) return 0;
    st = &g_stream[stream];
    if (st->state != 2) return 0;
    w = st->wr;
    space = RING - (w - st->rd);
    if (space < 4) return 0;
    n = (unsigned)count < space - 4 ? (unsigned)count : space - 4;
    for (i = 0; i < n; i++) {
        unsigned at = ((w + i) & (RING - 1)) * 2;
        st->ring[at] = frames[i * 2];
        st->ring[at + 1] = frames[i * 2 + 1];
    }
    __sync_synchronize();
    st->wr = w + n;
    return (int)n;
}

int audio_stream_queued(int stream) {
    const Stream *st;
    if (stream < 0 || stream >= AUDIO_STREAMS) return 0;
    st = &g_stream[stream];
    return st->state == 2 ? (int)(st->wr - st->rd) : 0;
}
