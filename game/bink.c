/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bink.h"

#include "common.h"
#include "plat.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's Bink videos through FFmpeg (bink.h). Written from FFmpeg's documented API (avformat.h, avcodec.h); the
   game's own use of binkw32.dll is in spec_pc_video 9.15 (one frame at a time, the first sound track, back to the
   first frame after the last). */

#define IO_BUFFER (32 * 1024)

/* libavutil's transforms of doubles and of 32-bit integers (tx_double.c, tx_int32.c) serve nothing of Bink's (its sound
   uses the float ones), yet libavutil's tx.c names their two lists of codelets, which brings both files into the program
   with their tables: 12.6 MiB of zeroed static memory (on the Vita, the program's own memory) and their code. The two
   lists are given here, empty: the linker then takes nothing from those files (they are the only names tx.c takes from
   them), and av_tx_init finds no transform of those types, as for any type it lacks. FFmpeg's source is not changed. */
const void *const ff_tx_codelet_list_double_c[] = {0};
const void *const ff_tx_codelet_list_int32_c[] = {0};

struct BinkFile {
    int fd;               /* -1: read from mem */
    uint8_t *mem;         /* the file's bytes (bink_open_memory), the video's own */
    int64_t size, pos;
    uint8_t *io_buffer;
    AVIOContext *io;
    AVFormatContext *fmt;
    AVCodecContext *video, *sound;
    int video_index, sound_index;
    AVPacket *packet;
    AVFrame *frame, *sound_frame;
    int w, h, frames, next, decoded; /* decoded: frames since the opening or the last rewind */
    double fps;
    int rate, channels;
    int16_t *pcm; /* interleaved stereo frames decoded, not yet used */
    int pcm_count, pcm_cap;
    uint64_t decode_us, convert_us;
};

static char g_error[200];

const char *bink_error(void) {
    return g_error;
}

static void set_error(const char *what, int err) {
    char text[AV_ERROR_MAX_STRING_SIZE];
    if (err) {
        av_strerror(err, text, sizeof(text));
        snprintf(g_error, sizeof(g_error), "%s: %s", what, text);
    } else {
        str_copy(g_error, sizeof(g_error), what);
    }
}

/* FFmpeg's own messages: its errors kept for bink_error (they go to no console of ours). */
static void ff_log(void *avcl, int level, const char *fmt, va_list vl) {
    (void)avcl;
    if (level > AV_LOG_ERROR) return;
    vsnprintf(g_error, sizeof(g_error), fmt, vl);
    {
        size_t n = strlen(g_error);
        while (n > 0 && (g_error[n - 1] == '\n' || g_error[n - 1] == '\r')) g_error[--n] = 0;
    }
}

const char *bink_version(void) {
    static char line[160];
    unsigned v = avcodec_version();
    snprintf(line, sizeof(line), "FFmpeg %s (libavcodec %u.%u.%u), %s", av_version_info(), v >> 16, (v >> 8) & 0xFF, v & 0xFF,
             avcodec_license());
    return line;
}

/* ---- the file, through the platform ---- */

static int io_read(void *opaque, uint8_t *buf, int n) {
    BinkFile *b = (BinkFile *)opaque;
    int got;
    if (b->pos >= b->size) return AVERROR_EOF;
    if ((int64_t)n > b->size - b->pos) n = (int)(b->size - b->pos);
    if (b->mem) {
        memcpy(buf, b->mem + b->pos, (size_t)n);
        b->pos += n;
        return n;
    }
    got = plat_pread(b->fd, buf, (size_t)n, (uint64_t)b->pos);
    if (got <= 0) return got == 0 ? AVERROR_EOF : AVERROR(EIO);
    b->pos += got;
    return got;
}

static int64_t io_seek(void *opaque, int64_t offset, int whence) {
    BinkFile *b = (BinkFile *)opaque;
    int64_t to;
    whence &= ~AVSEEK_FORCE;
    if (whence == AVSEEK_SIZE) return b->size;
    if (whence == SEEK_SET) to = offset;
    else if (whence == SEEK_CUR) to = b->pos + offset;
    else if (whence == SEEK_END) to = b->size + offset;
    else return -1;
    if (to < 0) return -1;
    b->pos = to;
    return to;
}

/* ---- opening ---- */

static AVCodecContext *open_decoder(const AVStream *st) {
    const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
    AVCodecContext *c;
    int err;
    if (!codec) {
        set_error("no decoder in this FFmpeg build", 0);
        return 0;
    }
    c = avcodec_alloc_context3(codec);
    if (!c) return 0;
    err = avcodec_parameters_to_context(c, st->codecpar);
    if (err >= 0) err = avcodec_open2(c, codec, 0);
    if (err < 0) {
        set_error("avcodec_open2", err);
        avcodec_free_context(&c);
        return 0;
    }
    return c;
}

static BinkFile *open_from(const char *path, uint8_t *mem, size_t mem_size, int sound) {
    static int logs_set;
    const AVInputFormat *demuxer;
    BinkFile *b;
    unsigned i;
    int err;
    if (!logs_set) {
        av_log_set_callback(ff_log);
        logs_set = 1;
    }
    g_error[0] = 0;
    b = (BinkFile *)calloc(1, sizeof(*b));
    if (!b) {
        free(mem);
        return 0;
    }
    b->fd = -1;
    if (mem) {
        b->mem = mem;
        b->size = (int64_t)mem_size;
    } else {
        b->fd = plat_open(path, PLAT_O_READ);
        if (b->fd < 0) {
            set_error("no such file", 0);
            free(b);
            return 0;
        }
        b->size = plat_seek(b->fd, 0, PLAT_SEEK_END);
    }
    b->video_index = b->sound_index = -1;
    b->io_buffer = (uint8_t *)av_malloc(IO_BUFFER);
    b->io = b->io_buffer ? avio_alloc_context(b->io_buffer, IO_BUFFER, 0, b, io_read, 0, io_seek) : 0;
    b->fmt = avformat_alloc_context();
    demuxer = av_find_input_format("bink");
    if (!b->io || !b->fmt || !demuxer || b->size <= 0) {
        if (!b->io) av_free(b->io_buffer);
        set_error(!demuxer ? "no bink demuxer in this FFmpeg build" : "out of memory", 0);
        goto fail;
    }
    b->fmt->pb = b->io;
    b->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    /* The demuxer is the bink one: no probing of the file. */
    err = avformat_open_input(&b->fmt, "", demuxer, 0);
    if (err < 0) {
        b->fmt = 0; /* freed by avformat_open_input */
        set_error("avformat_open_input", err);
        goto fail;
    }
    for (i = 0; i < b->fmt->nb_streams; i++) {
        AVStream *st = b->fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && b->video_index < 0) {
            b->video_index = (int)i;
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && sound && b->sound_index < 0) {
            /* The default track: the first (spec 9.15). */
            b->sound_index = (int)i;
        } else {
            st->discard = AVDISCARD_ALL;
        }
    }
    if (b->video_index < 0) {
        set_error("no video stream", 0);
        goto fail;
    }
    {
        AVStream *vs = b->fmt->streams[b->video_index];
        b->video = open_decoder(vs);
        if (!b->video) goto fail;
        b->w = vs->codecpar->width;
        b->h = vs->codecpar->height;
        b->frames = vs->duration > 0 && vs->duration < 1000000 ? (int)vs->duration : 0;
        b->fps = vs->avg_frame_rate.den > 0 ? av_q2d(vs->avg_frame_rate) : 0.0;
        if (b->w <= 0 || b->h <= 0 || b->fps <= 0.0) {
            set_error("bad video header", 0);
            goto fail;
        }
    }
    if (b->sound_index >= 0) {
        AVStream *as = b->fmt->streams[b->sound_index];
        b->sound = open_decoder(as);
        if (b->sound) {
            b->rate = b->sound->sample_rate;
            b->channels = b->sound->ch_layout.nb_channels;
            b->sound_frame = av_frame_alloc();
        }
        if (!b->sound || !b->sound_frame || b->rate <= 0 || b->channels < 1) {
            /* A video whose sound cannot be decoded plays without it. */
            if (b->sound) avcodec_free_context(&b->sound);
            as->discard = AVDISCARD_ALL;
            b->sound_index = -1;
            b->rate = b->channels = 0;
        }
    }
    b->packet = av_packet_alloc();
    b->frame = av_frame_alloc();
    if (!b->packet || !b->frame) {
        set_error("out of memory", 0);
        goto fail;
    }
    return b;
fail:
    bink_close(b);
    return 0;
}

void bink_close(BinkFile *b) {
    if (!b) return;
    av_frame_free(&b->frame);
    av_frame_free(&b->sound_frame);
    av_packet_free(&b->packet);
    avcodec_free_context(&b->video);
    avcodec_free_context(&b->sound);
    if (b->fmt) avformat_close_input(&b->fmt);
    if (b->io) {
        av_freep(&b->io->buffer);
        avio_context_free(&b->io);
    }
    if (b->fd >= 0) plat_close(b->fd);
    free(b->mem);
    free(b->pcm);
    free(b);
}

BinkFile *bink_open(const char *path, int sound) {
    return open_from(path, 0, 0, sound);
}

BinkFile *bink_open_memory(uint8_t *data, size_t size, int sound) {
    if (!data || !size) {
        free(data);
        set_error("no such file", 0);
        return 0;
    }
    return open_from(0, data, size, sound);
}

int bink_width(const BinkFile *b) {
    return b ? b->w : 0;
}

int bink_height(const BinkFile *b) {
    return b ? b->h : 0;
}

int bink_frames(const BinkFile *b) {
    return b ? b->frames : 0;
}

double bink_fps(const BinkFile *b) {
    return b ? b->fps : 0.0;
}

int bink_sound_rate(const BinkFile *b) {
    return b ? b->rate : 0;
}

int bink_sound_channels(const BinkFile *b) {
    return b ? b->channels : 0;
}

/* ---- sound ---- */

static int16_t to_s16(float v) {
    int s = (int)(v * 32768.0f + (v >= 0.0f ? 0.5f : -0.5f));
    return (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
}

static void sound_frame_keep(BinkFile *b, const AVFrame *f) {
    int n = f->nb_samples, i;
    int ch = f->ch_layout.nb_channels > 0 ? f->ch_layout.nb_channels : b->channels;
    int16_t *dst;
    if (n <= 0 || ch < 1) return;
    if (b->pcm_count + n > b->pcm_cap) {
        int cap = b->pcm_cap ? b->pcm_cap : 4096;
        int16_t *grown;
        while (cap < b->pcm_count + n) cap *= 2;
        grown = (int16_t *)realloc(b->pcm, (size_t)cap * 2u * sizeof(int16_t));
        if (!grown) return;
        b->pcm = grown;
        b->pcm_cap = cap;
    }
    dst = b->pcm + (size_t)b->pcm_count * 2u;
    for (i = 0; i < n; i++) {
        float l, r;
        if (f->format == AV_SAMPLE_FMT_FLTP) {
            l = ((const float *)f->extended_data[0])[i];
            r = ch > 1 ? ((const float *)f->extended_data[1])[i] : l;
        } else if (f->format == AV_SAMPLE_FMT_FLT) {
            l = ((const float *)f->extended_data[0])[i * ch];
            r = ch > 1 ? ((const float *)f->extended_data[0])[i * ch + 1] : l;
        } else if (f->format == AV_SAMPLE_FMT_S16) {
            l = ((const int16_t *)f->extended_data[0])[i * ch] * (1.0f / 32768.0f);
            r = ch > 1 ? ((const int16_t *)f->extended_data[0])[i * ch + 1] * (1.0f / 32768.0f) : l;
        } else {
            return;
        }
        dst[i * 2] = to_s16(l);
        dst[i * 2 + 1] = to_s16(r);
    }
    b->pcm_count += n;
}

static void sound_packet(BinkFile *b, const AVPacket *p) {
    if (avcodec_send_packet(b->sound, p) < 0) return;
    while (avcodec_receive_frame(b->sound, b->sound_frame) >= 0) {
        sound_frame_keep(b, b->sound_frame);
        av_frame_unref(b->sound_frame);
    }
}

const int16_t *bink_sound_peek(const BinkFile *b, int *count) {
    *count = b ? b->pcm_count : 0;
    return b ? b->pcm : 0;
}

void bink_sound_drop(BinkFile *b, int n) {
    if (!b || n <= 0) return;
    if (n >= b->pcm_count) {
        b->pcm_count = 0;
        return;
    }
    memmove(b->pcm, b->pcm + (size_t)n * 2u, (size_t)(b->pcm_count - n) * 2u * sizeof(int16_t));
    b->pcm_count -= n;
}

void bink_times(const BinkFile *b, uint64_t *decode_us, uint64_t *convert_us) {
    *decode_us = b ? b->decode_us : 0;
    *convert_us = b ? b->convert_us : 0;
}

/* ---- pictures ---- */

/* RAD's conversion, as the game's binkw32.dll (1.8f) gives it (spec_pc_video 9.15): read as a black box, the DLL loaded
   by a 32-bit tool and its pictures (BinkCopyToBuffer) compared with the planes FFmpeg decodes from the same frames;
   FFmpeg's Y, Cb and Cr are the DLL's, byte for byte, and the rule below gives every one of the 7.9 million pixels of
   seven installed videos (ISILogo, PreGame, the two rFm banners, main and logo of UIData\movies, a RallyWorld chrono).
   Each pixel takes the Cb and Cr of its 2 x 2 block. In sixteenths of a level:
     l  = floor(Y x 19081 / 1024)                     1.16461 a step of Y
     cr = 13 (Cr - 128), one less below 128           the floor of 13.0078125 (Cr - 128)
     cb = 6.5 (Cb - 128), the half away from 0        (13 (Cb - 128) + 1) >> 1 above 128, 13 (Cb - 128) >> 1 below
     R = (l + 2 cr - 302) >> 4     G = (l - cb - cr - 282) >> 4     B = (l + 5 cb - 307) >> 4
   each shifted by its floor, then bounded to 0..255. Every sum stays within 16 bits: the same steps in C and NEON, one
   result on both machines. Alpha: the video's plane when it has one, else 255. The DLL writes 0 there (surface 5, the
   game's A8R8G8B8 textures of the menus' backgrounds and full-screen videos), but the game draws both quads without the
   alpha (polygon type 16, the full-screen one with a vertex colour whose alpha is 0 too), and a scene's video texture
   takes the display's format (X8R8G8B8 here: surface 3, no alpha): 255 draws the same pictures. */
static uint8_t to8(int sum) {
    int v = sum >> 4;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* Pixels x0..n-1 of a row (C). */
static void row_c(const uint8_t *y, const uint8_t *u, const uint8_t *v, const uint8_t *a, uint8_t *out, int x0, int n) {
    int x;
    for (x = x0; x < n; x++) {
        int d = (int)u[x >> 1] - 128, e = (int)v[x >> 1] - 128;
        int l = (int)(((unsigned)y[x] * 19081u) >> 10);
        int cr = 13 * e - (e < 0), t = 13 * d;
        int cb = (t + (t >= 0)) >> 1;
        uint8_t *o = out + (size_t)x * 4u;
        o[0] = to8(l + 2 * cr - 302);
        o[1] = to8(l - cb - cr - 282);
        o[2] = to8(l + 5 * cb - 307);
        o[3] = a ? a[x] : 255;
    }
}

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
/* l of 8 pixels: Y x 19081 in 32 bits, shifted by 10. */
static int16x8_t luma8(uint8x8_t yb) {
    uint16x8_t y16 = vmovl_u8(yb);
    uint16x4_t lo = vshrn_n_u32(vmull_n_u16(vget_low_u16(y16), 19081), 10);
    uint16x4_t hi = vshrn_n_u32(vmull_n_u16(vget_high_u16(y16), 19081), 10);
    return vreinterpretq_s16_u16(vcombine_u16(lo, hi));
}

/* The same steps on 16 pixels at a time (n a multiple of 16); row_c gives the same bytes. */
static void row_neon(const uint8_t *y, const uint8_t *u, const uint8_t *v, const uint8_t *a, uint8_t *out, int n) {
    int x;
    for (x = 0; x < n; x += 16) {
        uint8x16_t yb = vld1q_u8(y + x);
        int16x8_t d = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(u + (x >> 1)), vdup_n_u8(128)));
        int16x8_t e = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(v + (x >> 1)), vdup_n_u8(128)));
        /* cr = 13 e - 1 when e < 0 (e >> 15 is -1 there); cb = (13 d + 1 + (13 d >> 15)) >> 1. */
        int16x8_t cr = vaddq_s16(vmulq_n_s16(e, 13), vshrq_n_s16(e, 15));
        int16x8_t t = vmulq_n_s16(d, 13);
        int16x8_t cb = vshrq_n_s16(vaddq_s16(vaddq_s16(t, vdupq_n_s16(1)), vshrq_n_s16(t, 15)), 1);
        int16x8_t kr = vsubq_s16(vshlq_n_s16(cr, 1), vdupq_n_s16(302));
        int16x8_t kg = vsubq_s16(vnegq_s16(vaddq_s16(cb, cr)), vdupq_n_s16(282));
        int16x8_t kb = vsubq_s16(vaddq_s16(vshlq_n_s16(cb, 2), cb), vdupq_n_s16(307));
        int16x8x2_t r2 = vzipq_s16(kr, kr), g2 = vzipq_s16(kg, kg), b2 = vzipq_s16(kb, kb);
        int16x8_t llo = luma8(vget_low_u8(yb)), lhi = luma8(vget_high_u8(yb));
        uint8x16x4_t px;
        /* vqshrun: the arithmetic shift, then bounded to 0..255 (no rounding), as to8. */
        px.val[0] = vcombine_u8(vqshrun_n_s16(vaddq_s16(llo, r2.val[0]), 4), vqshrun_n_s16(vaddq_s16(lhi, r2.val[1]), 4));
        px.val[1] = vcombine_u8(vqshrun_n_s16(vaddq_s16(llo, g2.val[0]), 4), vqshrun_n_s16(vaddq_s16(lhi, g2.val[1]), 4));
        px.val[2] = vcombine_u8(vqshrun_n_s16(vaddq_s16(llo, b2.val[0]), 4), vqshrun_n_s16(vaddq_s16(lhi, b2.val[1]), 4));
        px.val[3] = a ? vld1q_u8(a + x) : vdupq_n_u8(255);
        vst4q_u8(out + (size_t)x * 4u, px);
    }
}
#endif

void bink_yuv420_rgba(const uint8_t *y, int y_stride, const uint8_t *u, int u_stride, const uint8_t *v, int v_stride, const uint8_t *a,
                      int a_stride, int w, int h, uint8_t *rgba) {
    int row;
    for (row = 0; row < h; row++) {
        const uint8_t *yr = y + (size_t)row * (size_t)y_stride;
        const uint8_t *ur = u + (size_t)(row >> 1) * (size_t)u_stride;
        const uint8_t *vr = v + (size_t)(row >> 1) * (size_t)v_stride;
        const uint8_t *ar = a ? a + (size_t)row * (size_t)a_stride : 0;
        uint8_t *out = rgba + (size_t)row * (size_t)w * 4u;
        int done = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        done = w & ~15;
        row_neon(yr, ur, vr, ar, out, done);
#endif
        row_c(yr, ur, vr, ar, out, done, w);
    }
}

/* Test word "binkcheck" (bink.h): the conversion (NEON on the Vita) against the C steps over every Y, Cb and Cr. */
int bink_conversion_check(void) {
    enum { N = 64 };
    uint8_t yb[N], ub[N / 2], vb[N / 2], ab[N], o1[N * 4], o2[N * 4];
    int y0, c, mismatches = 0, i;
    for (y0 = 0; y0 < 256; y0 += N) {
        for (c = 0; c < 65536; c += N / 2) {
            for (i = 0; i < N; i++) {
                yb[i] = (uint8_t)(y0 + i);
                ab[i] = (uint8_t)(i * 7);
            }
            for (i = 0; i < N / 2; i++) {
                ub[i] = (uint8_t)((c + i) & 255);
                vb[i] = (uint8_t)((c + i) >> 8);
            }
            row_c(yb, ub, vb, ab, o1, 0, N);
            bink_yuv420_rgba(yb, N, ub, N / 2, vb, N / 2, ab, N, N, 1, o2);
            if (memcmp(o1, o2, sizeof(o1)) != 0) mismatches++;
        }
    }
    return mismatches;
}

int bink_next(BinkFile *b, uint8_t *rgba) {
    int err, frame_no;
    uint64_t t0 = thread_now_us(), t1;
    if (!b) return -1;
    while (1) {
        err = av_read_frame(b->fmt, b->packet);
        if (err == AVERROR_EOF && b->decoded > 0) {
            /* After the last frame Bink goes back to its first. */
            if (bink_rewind(b) < 0) return -1;
            continue;
        }
        if (err < 0) {
            set_error("av_read_frame", err);
            return -1;
        }
        if (b->packet->stream_index == b->sound_index && b->sound) {
            sound_packet(b, b->packet);
            av_packet_unref(b->packet);
            continue;
        }
        if (b->packet->stream_index != b->video_index) {
            av_packet_unref(b->packet);
            continue;
        }
        err = avcodec_send_packet(b->video, b->packet);
        av_packet_unref(b->packet);
        if (err < 0) {
            set_error("avcodec_send_packet", err);
            return -1;
        }
        err = avcodec_receive_frame(b->video, b->frame);
        if (err == AVERROR(EAGAIN)) continue;
        if (err < 0) {
            set_error("avcodec_receive_frame", err);
            return -1;
        }
        break;
    }
    t1 = thread_now_us();
    b->decode_us += t1 - t0;
    if (rgba && (b->frame->format == AV_PIX_FMT_YUV420P || b->frame->format == AV_PIX_FMT_YUVA420P)) {
        int w = b->frame->width < b->w ? b->frame->width : b->w, h = b->frame->height < b->h ? b->frame->height : b->h;
        bink_yuv420_rgba(b->frame->data[0], b->frame->linesize[0], b->frame->data[1], b->frame->linesize[1], b->frame->data[2],
                         b->frame->linesize[2], b->frame->format == AV_PIX_FMT_YUVA420P ? b->frame->data[3] : 0, b->frame->linesize[3], w, h,
                         rgba);
    }
    av_frame_unref(b->frame);
    b->convert_us += thread_now_us() - t1;
    frame_no = b->next;
    b->next = b->frames > 0 ? (b->next + 1) % b->frames : b->next + 1;
    b->decoded++;
    return frame_no;
}

int bink_rewind(BinkFile *b) {
    int err;
    if (!b) return -1;
    /* The bink demuxer seeks to its first frame whatever the time asked. */
    err = av_seek_frame(b->fmt, b->video_index, 0, AVSEEK_FLAG_BACKWARD);
    if (err < 0) {
        set_error("av_seek_frame", err);
        return -1;
    }
    avcodec_flush_buffers(b->video);
    if (b->sound) avcodec_flush_buffers(b->sound);
    b->pcm_count = 0;
    b->next = b->decoded = 0;
    return 0;
}
