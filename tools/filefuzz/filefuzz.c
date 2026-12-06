/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The fuzz targets of the readers a downloaded file goes through (docs/MULTIPLAYER.md, step 3, "Security"): the port
   reads a downloaded mod only through the readers it reads an installed one with, so each of them gets the same
   treatment as the protocol's (tools/netfuzz): random and mutated inputs, each copied to the very end of a page whose next
   page cannot be read, under UndefinedBehaviorSanitizer (zig cc, any machine) or libFuzzer with AddressSanitizer
   (clang, Linux: tools/filefuzz/build.py --libfuzzer). The readers: the MAS archive (game/mas.c, from memory), the GMT
   mesh (gmt.c, its decryption gmtcrypt.c), the textures (image.c: DDS, TGA, BMP; jpeg.c, png.c), the WAV sound
   (sndfmt.c), the INI-type files (the SFX reader and the sound scripts, sndfmt.c), the shaders' assembly turned into HLSL
   (asm.c), the menu themes' store (themestore.c: a theme's sys.save file, read back, written again and read again),
   a downloaded file's bytes as they travel (netwire.c: stored, or deflated and inflated on the way within its announced
   size: a trapped archive must be refused before it makes a byte too many), an archive sent whole (netzip.c: its layout
   read from its last bytes and its local headers, its rules, its pieces covering it), a server's copy's note (srvnote.c:
   the copy.ini beside an archive of Mods/Servers, read, written again and read again to the same note),
   and, built from the whole files that hold them (whole_*.c, build.py's stubs answering the rest), the scene
   file and the AIW as track.c reads them, the AIW as the AI reads it (ai.c), the cockpit information (cockpit.c) and a
   mod's HLSL shaders (hlsl.c). The seeds are small valid files written here (no file of the game). A run ends with the inputs per target and how many each
   reader accepted; exit code 0: no fault.
*/

#include "asm.h"
#include "gmt.h"
#include "image.h"
#include "jpeg.h"
#include "mas.h"
#include "png.h"
#include "sndfmt.h"
#include "netwire.h"
#include "netzip.h"
#include "srvnote.h"
#include "themestore.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

enum { F_MAS, F_GMT, F_DDS, F_TGA, F_BMP, F_JPG, F_PNG, F_WAV, F_SFX, F_SCRIPT, F_ASM, F_SCN, F_AIW, F_COCKPIT, F_HLSL, F_STORE, F_WIRE,
       F_ZIP, F_NOTE,
       F_COUNT };
static const char *const k_names[F_COUNT] = {"MAS", "GMT", "DDS", "TGA", "BMP", "JPEG", "PNG", "WAV", "SFX (INI-type)", "sound script",
                                             "shader assembly", "SCN (track.c)", "AIW (track.c, ai.c)", "cockpit info", "HLSL (hlsl.c)", "theme store",
                                             "a downloaded file on the way (netwire.c)", "an archive sent whole (netzip.c)",
                                             "a server's copy's note (srvnote.c)",
};

/* The whole files' targets (whole_*.c) and the input a reader opens by name (stubs.c's read_file). */
int ff_scn(const char *text);
int ff_aiw(const char *text);
int ff_aiw_ai(void);
int ff_cockpit(const char *text);
int ff_hlsl(void);
extern const uint8_t *g_ff_in;
extern size_t g_ff_in_n;
static unsigned long g_runs[F_COUNT], g_ok[F_COUNT];

/* An archive in memory for netzip_read. */
typedef struct ZipMem {
    const uint8_t *p;
    size_t n;
} ZipMem;
static int zip_mem_pread(void *ctx, void *buf, size_t k, uint64_t at) {
    const ZipMem *m = ctx;
    if (at > m->n || k > m->n - at) return 0;
    memcpy(buf, m->p + at, k);
    return 1;
}

/* A text input, ended by a zero, as the game's loaders give a text to its readers. In the standalone run it is placed at
   the end of the guard page, its zero the last byte that can be read, so that a reader going past the zero stops the run
   as a read past a binary input does; with libFuzzer it is a copy that AddressSanitizer watches. */
static char *text_in(const uint8_t *p, size_t n);
static void text_out(char *text);

static int _stricmp_port(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return x - y;
    }
    return *a - *b;
}

static void str_copy_safe(char *out, const char *in) {
    strcpy(out, in);
}


static int one(int t, const uint8_t *p, size_t n) {
    int ok = 0;
    switch (t) {
    case F_MAS: {
        uint8_t *out = 0;
        size_t sz = 0;
        /* Its first member by the name its record gives (mas_member_name), else a name of the seed's. */
        char name[120] = "a.txt";
        if (n >= 0x120 && !mas_member_name(p + 0x20, name, sizeof(name), 0)) str_copy_safe(name, "a.txt");
        ok = mas_extract(p, n, name[0] ? name : "a.txt", &out, &sz);
        free(out);
        break;
    }
    case F_GMT: {
        GmtMesh m;
        memset(&m, 0, sizeof(m));
        ok = gmt_parse_full(p, n, &m);
        if (ok) gmt_free(&m);
        break;
    }
    case F_DDS:
    case F_TGA:
    case F_BMP: {
        /* The whole decode, then what the loads read of the same file: its kind in words, its formats, its sides, its
           levels (a DDS's stored ones; a picture read by bands at a smaller level, image_decode_level). */
        Image im;
        const char *name = t == F_TGA ? "x.tga" : t == F_BMP ? "x.bmp" : "x.dds";
        char kind[160];
        int w = 0, h = 0, bits[4], l;
        memset(&im, 0, sizeof(im));
        ok = t == F_DDS ? image_dds_decode(p, n, 0, &im) : image_decode(name, p, n, &im);
        if (ok) free(im.rgba);
        image_describe(name, p, n < 128 ? n : 128, n, kind, sizeof(kind));
        image_describe(name, p, n, n, kind, sizeof(kind));
        (void)image_format_alpha(name, p, n, image_file_alpha(name, p, n));
        (void)image_auto_dxt_format(name, p, n);
        image_dxt_source_bits(p, n, bits);
        if (t == F_DDS) {
            for (l = 0; l < 4; l++) {
                memset(&im, 0, sizeof(im));
                if (image_dds_decode_level(p, n, l, 0, &im)) free(im.rgba);
            }
        } else {
            (void)image_level_size(name, p, n, 1, 0, &w, &h);
            (void)image_cap_levels(name, p, n, 2, &w, &h);
            for (l = 1; l < 3; l++) {
                memset(&im, 0, sizeof(im));
                if (image_decode_level(name, p, n, 1, IMAGE_KEY_STAGE, l, 0, &im)) free(im.rgba);
            }
        }
        break;
    }
    case F_JPG: {
        Image im;
        memset(&im, 0, sizeof(im));
        ok = jpeg_decode(p, n, &im);
        if (ok) free(im.rgba);
        break;
    }
    case F_PNG: {
        Image im;
        memset(&im, 0, sizeof(im));
        ok = png_decode(p, n, &im);
        if (ok) free(im.rgba);
        break;
    }
    case F_WAV: {
        Pcm pcm;
        memset(&pcm, 0, sizeof(pcm));
        ok = wav_decode(p, n, &pcm);
        if (ok) pcm_free(&pcm);
        break;
    }
    case F_SCN:
    case F_AIW:
    case F_COCKPIT:
    case F_HLSL: {
        char *text = malloc(n + 1);
        memcpy(text, p, n);
        text[n] = 0;
        g_ff_in = p;
        g_ff_in_n = n;
        if (t == F_SCN) ok = ff_scn(text);
        else if (t == F_AIW) ok = ff_aiw(text) && ff_aiw_ai();
        else if (t == F_COCKPIT) ok = ff_cockpit(text);
        else ok = ff_hlsl();
        g_ff_in = 0;
        g_ff_in_n = 0;
        free(text);
        break;
    }
    case F_SFX:
    case F_SCRIPT:
    case F_ASM: {
        char *text = text_in(p, n);
        if (t == F_SFX) {
            Sfx sfx;
            sfx_defaults(&sfx);
            sfx_parse(&sfx, text);
            ok = 1;
        } else if (t == F_SCRIPT) {
            ScriptNode *s = script_parse(text);
            ok = s != 0;
            script_free(s);
        } else {
            static const int8_t st[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            char err[200];
            char *h = asm_to_hlsl(text, "main", st, err, sizeof(err));
            ok = h != 0;
            free(h);
        }
        text_out(text);
        break;
    }
    case F_STORE: {
        /* read, written again, read again: the same keys, the same texts */
        static ThemeStore a, b;
        size_t wn = 0;
        uint8_t *w;
        int i;
        ok = themestore_parse(&a, p, n);
        w = themestore_write(&a, &wn);
        if (w) {
            if (!themestore_parse(&b, w, wn) || b.n != a.n || b.bytes != a.bytes) abort();
            for (i = 0; i < a.n; i++) {
                size_t len = 0;
                const char *t = themestore_get(&b, a.e[i].key, &len);
                if (!t || len != a.e[i].len || memcmp(t, a.e[i].text, len) != 0) abort();
            }
            free(w);
        }
        themestore_free(&a);
        themestore_free(&b);
        break;
    }
    case F_WIRE: {
        /* [method: 0 stored, else deflated][the announced size, 4 bytes][the cut sizes' seed] then the bytes on the way,
           given in pieces: whatever comes, nothing is made past the announced size and nothing past the bytes on the way
           is taken; an accepted end has every byte and the stream's end. */
        static NetWire w;
        uint64_t size;
        size_t at = 6, cut;
        int method;
        if (n < 6) break;
        method = p[0] ? NET_WIRE_DEFLATE : NET_WIRE_STORED;
        size = (uint64_t)p[1] | (uint64_t)p[2] << 8 | (uint64_t)p[3] << 16 | (uint64_t)(p[4] & 0x3F) << 24;
        cut = 1 + p[5] % 97;
        if (method == NET_WIRE_STORED) size = n - 6;
        if (!netwire_begin(&w, method, size, n - 6)) break;
        while (at < n) {
            size_t k = n - at < cut ? n - at : cut;
            int r = netwire_add(&w, p + at, k);
            if (w.out > w.size || w.in > w.wsize) abort();
            if (!r) break;
            at += k;
            cut = 1 + (cut * 7 + 3) % 1200;
        }
        {
            /* (netwire_result: the stream's end as netwire_end checks it, without a manifest's hash to compare) */
            uint8_t sha[32];
            uint32_t crc;
            ok = netwire_result(&w, sha, &crc);
            if (ok && (w.in != w.wsize || w.out != w.size || (w.method == NET_WIRE_DEFLATE && !w.ended))) abort();
        }
        if (w.z) abort();
        break;
    }
    case F_ZIP: {
        /* the layout and the rules of an archive sent whole: whatever comes, the members accepted lie in the file, in
           order, without overlapping, and the pieces cover the file from its first byte to its last */
        NetZip z;
        NetZipIo io;
        char why[160];
        int r, i, np;
        static NetZipPiece pc[4096];
        ZipMem m;
        m.p = p, m.n = n;
        io.ctx = &m, io.pread = zip_mem_pread, io.size = n;
        r = netzip_read(&io, 1, (int)(n & 1), &z, why, sizeof(why));
        ok = r != NETZIP_REFUSED;
        if (ok) {
            uint64_t at = 0;
            for (i = 0; i < z.n; i++) {
                if (z.m[i].lh != at || z.m[i].data < z.m[i].lh + 30 || z.m[i].data + z.m[i].csize > z.m[i].end || z.m[i].end > z.cd_off) abort();
                at = z.m[i].end;
            }
            if (at != z.cd_off || z.cd_off > n) abort();
            np = netzip_pieces(&z, n, pc, 4096);
            if (np <= 4096) {
                at = 0;
                for (i = 0; i < np; i++) {
                    if (pc[i].off != at || pc[i].len == 0 || pc[i].len > NET_ZIP_PIECE) abort();
                    at += pc[i].len;
                }
                if (at != n) abort();
            }
        }
        netzip_free(&z);
        break;
    }
    case F_NOTE: {
        /* a server's copy's note: whatever comes, a note refused is all zero; a note read is valid, written again
           within SRVNOTE_MAX and read again to the very same note, and so is it with a last read taken from the input */
        static const uint8_t zero[sizeof(SrvNote)];
        static char text[SRVNOTE_MAX + 1];
        SrvNote a, b;
        size_t wn;
        ok = srvnote_read((const char *)p, n, &a);
        if (!ok) {
            if (memcmp(&a, zero, sizeof(a)) != 0) abort();
            break;
        }
        if (!srvnote_valid(&a)) abort();
        wn = srvnote_write(&a, text, sizeof(text));
        if (!wn || wn > SRVNOTE_MAX || strlen(text) != wn) abort();
        if (!srvnote_read(text, wn, &b) || memcmp(&a, &b, sizeof(a)) != 0) abort();
        if (n >= 8) {
            uint64_t t = 0;
            int k;
            for (k = 0; k < 8; k++) t = t << 8 | p[n - 8 + k];
            a.last_read = (long long)(t % (uint64_t)(srvnote_seconds(9999, 12, 31, 23, 59, 59) + 1));
            wn = srvnote_write(&a, text, sizeof(text));
            if (!wn || !srvnote_read(text, wn, &b) || memcmp(&a, &b, sizeof(a)) != 0) abort();
        }
        break;
    }
    }
    return ok;
}

#ifdef FILEFUZZ_LIBFUZZER
static char *text_in(const uint8_t *p, size_t n) {
    char *text = malloc(n + 1);
    memcpy(text, p, n);
    text[n] = 0;
    return text;
}
static void text_out(char *text) {
    free(text);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 1) return 0;
    one(data[0] % F_COUNT, data + 1, size - 1);
    return 0;
}
#else

static uint64_t g_rng;
static uint32_t rnd(void) {
    g_rng = g_rng * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(g_rng >> 33);
}

/* The input at the end of a page whose next page cannot be read: a read past it stops the run. */
static uint8_t *g_page;
static size_t g_page_size;
static void guard_init(void) {
    g_page_size = 1u << 22;
#ifdef _WIN32
    g_page = VirtualAlloc(0, g_page_size + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    {
        DWORD old;
        VirtualProtect(g_page + g_page_size, 4096, PAGE_NOACCESS, &old);
    }
#else
    g_page = mmap(0, g_page_size + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mprotect(g_page + g_page_size, 4096, PROT_NONE);
#endif
}
static const uint8_t *guarded(const uint8_t *d, size_t n) {
    uint8_t *p = g_page + g_page_size - n;
    memcpy(p, d, n);
    return p;
}
static char *text_in(const uint8_t *p, size_t n) {
    char *text;
    if (n + 1 > g_page_size) {
        text = malloc(n + 1);
        memcpy(text, p, n);
    } else {
        text = (char *)g_page + g_page_size - n - 1;
        memmove(text, p, n);
    }
    text[n] = 0;
    return text;
}
static void text_out(char *text) {
    if ((uint8_t *)text < g_page || (uint8_t *)text >= g_page + g_page_size) free(text);
}

typedef struct Seed {
    int t;
    uint8_t *d;
    size_t n;
} Seed;
static Seed g_seed[256];
static int g_seeds;
static void seed(int t, const void *d, size_t n) {
    if (g_seeds >= 256 || n > (1u << 22)) return;
    g_seed[g_seeds].t = t;
    g_seed[g_seeds].d = malloc(n);
    memcpy(g_seed[g_seeds].d, d, n);
    g_seed[g_seeds].n = n;
    g_seeds++;
}
static void le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static void le16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8);
}

/* Small valid files of each format, written here. */
static void seeds(void) {
    uint8_t b[4096];
    memset(b, 0, sizeof(b));
    {
        /* A MAS of one stored member (mas.h: the count at byte 20, 256-byte records from 0x20; the name, the raw size at
           0xF0 and the stored size at 0xF4; the data after the directory). */
        static const char sig[16] = "GMOTORMAS10";
        memcpy(b, sig, 16);
        le32(b + 20, 1);
        strcpy((char *)b + 0x20 + 16, "a.txt");
        le32(b + 0x20 + 0xF0, 5);
        le32(b + 0x20 + 0xF4, 5);
        memcpy(b + 0x20 + 256, "hello", 5);
        seed(F_MAS, b, 0x20 + 256 + 5);
    }
    {
        /* A TGA 2 x 2, 24 bits. */
        uint8_t t[18 + 12];
        memset(t, 0, sizeof(t));
        t[2] = 2;
        le16(t + 12, 2);
        le16(t + 14, 2);
        t[16] = 24;
        memset(t + 18, 0x80, 12);
        seed(F_TGA, t, sizeof(t));
    }
    {
        /* The other kinds D3DX reads (spec_materiaux_textures 12), 4 x 4: a palette TGA of 24-bit entries, a grey one, a
           16-bit run-length one stored top row first, right column first. */
        uint8_t t[18 + 6 + 16];
        memset(t, 0, sizeof(t));
        t[1] = 1, t[2] = 1, t[7] = 24, t[16] = 8;
        le16(t + 5, 2);
        le16(t + 12, 4);
        le16(t + 14, 4);
        memset(t + 18, 0x90, 6);
        memset(t + 24, 1, 16);
        seed(F_TGA, t, sizeof(t));
        t[1] = 0, t[2] = 3, t[7] = 0;
        le16(t + 5, 0);
        seed(F_TGA, t, 18 + 16);
        memset(t, 0, sizeof(t));
        t[2] = 10, t[16] = 16, t[17] = 0x30;
        le16(t + 12, 4);
        le16(t + 14, 4);
        t[18] = 0x83, t[19] = 0x1F, t[20] = 0x80;
        t[21] = 0x83, t[22] = 0xE0, t[23] = 0x03;
        t[24] = 0x87, t[25] = 0xFF, t[26] = 0xFF;
        seed(F_TGA, t, 27);
    }
    {
        /* BMP: 8-bit run-length (one run a row), 4-bit indices, 16-bit bit fields 4444 in a 56-byte header, the core
           header with 8-bit indices. */
        uint8_t m[14 + 56 + 64 + 32];
        memset(m, 0, sizeof(m));
        m[0] = 'B', m[1] = 'M';
        le32(m + 10, 54 + 8);
        le32(m + 14, 40);
        le32(m + 18, 4);
        le32(m + 22, 4);
        le16(m + 26, 1);
        le16(m + 28, 8);
        le32(m + 30, 1);
        le32(m + 46, 2);
        memset(m + 54, 0x60, 8);
        m[62] = 4, m[63] = 1, m[64] = 0, m[65] = 0, m[66] = 2, m[67] = 0, m[68] = 0, m[69] = 1;
        seed(F_BMP, m, 70);
        le16(m + 28, 4);
        le32(m + 30, 0);
        memset(m + 62, 0x10, 8);
        seed(F_BMP, m, 70);
        memset(m, 0, sizeof(m));
        m[0] = 'B', m[1] = 'M';
        le32(m + 10, 14 + 56);
        le32(m + 14, 56);
        le32(m + 18, 4);
        le32(m + 22, (uint32_t)-4);
        le16(m + 26, 1);
        le16(m + 28, 16);
        le32(m + 30, 3);
        le32(m + 54, 0xF00);
        le32(m + 58, 0xF0);
        le32(m + 62, 0xF);
        le32(m + 66, 0xF000);
        memset(m + 70, 0xA5, 32);
        seed(F_BMP, m, 14 + 56 + 32);
        memset(m, 0, sizeof(m));
        m[0] = 'B', m[1] = 'M';
        le32(m + 10, 26 + 6);
        le32(m + 14, 12);
        le16(m + 18, 4);
        le16(m + 20, 4);
        le16(m + 22, 1);
        le16(m + 24, 8);
        memset(m + 26, 0x33, 6);
        memset(m + 32, 1, 16);
        seed(F_BMP, m, 48);
    }
    {
        /* A BMP 2 x 2, 24 bits. */
        uint8_t m[54 + 16];
        memset(m, 0, sizeof(m));
        m[0] = 'B', m[1] = 'M';
        le32(m + 2, sizeof(m));
        le32(m + 10, 54);
        le32(m + 14, 40);
        le32(m + 18, 2);
        le32(m + 22, 2);
        le16(m + 26, 1);
        le16(m + 28, 24);
        memset(m + 54, 0x40, 16);
        seed(F_BMP, m, sizeof(m));
    }
    {
        /* A DDS 4 x 4, DXT1, one level. */
        uint8_t d[128 + 8];
        memset(d, 0, sizeof(d));
        memcpy(d, "DDS ", 4);
        le32(d + 4, 124);
        le32(d + 8, 0x1007);
        le32(d + 12, 4);
        le32(d + 16, 4);
        le32(d + 76, 32);
        le32(d + 80, 4);
        memcpy(d + 84, "DXT1", 4);
        le32(d + 108, 0x1000);
        memset(d + 128, 0x55, 8);
        seed(F_DDS, d, sizeof(d));
    }
    {
        /* Uncompressed DDS the game copies as they are into a texture of another size (spec_materiaux_textures 12):
           R8G8B8, L8 with two levels, V8U8, A2R10G10B10 (D3DX's naming). */
        uint8_t d[128 + 64];
        memset(d, 0, sizeof(d));
        memcpy(d, "DDS ", 4);
        le32(d + 4, 124);
        le32(d + 8, 0x1007);
        le32(d + 12, 4);
        le32(d + 16, 4);
        le32(d + 76, 32);
        le32(d + 80, 0x40);
        le32(d + 88, 24);
        le32(d + 92, 0xFF0000);
        le32(d + 96, 0xFF00);
        le32(d + 100, 0xFF);
        memset(d + 128, 0x5A, 48);
        seed(F_DDS, d, 128 + 48);
        le32(d + 28, 2);
        le32(d + 80, 0x20000);
        le32(d + 88, 8);
        le32(d + 92, 0xFF);
        seed(F_DDS, d, 128 + 20);
        le32(d + 28, 0);
        le32(d + 80, 0x80000);
        le32(d + 88, 16);
        le32(d + 92, 0xFF);
        le32(d + 96, 0xFF00);
        le32(d + 100, 0);
        seed(F_DDS, d, 128 + 32);
        le32(d + 80, 0x41);
        le32(d + 88, 32);
        le32(d + 92, 0x3FF);
        le32(d + 96, 0xFFC00);
        le32(d + 100, 0x3FF00000);
        le32(d + 104, 0xC0000000u);
        seed(F_DDS, d, 128 + 64);
    }
    {
        /* A WAV of 4 samples, 16 bits mono 22050 Hz. */
        uint8_t w[44 + 8];
        memset(w, 0, sizeof(w));
        memcpy(w, "RIFF", 4);
        le32(w + 4, 36 + 8);
        memcpy(w + 8, "WAVEfmt ", 8);
        le32(w + 16, 16);
        le16(w + 20, 1);
        le16(w + 22, 1);
        le32(w + 24, 22050);
        le32(w + 28, 44100);
        le16(w + 32, 2);
        le16(w + 34, 16);
        memcpy(w + 36, "data", 4);
        le32(w + 40, 8);
        seed(F_WAV, w, sizeof(w));
    }
    {
        static const char sfx[] = "VS_INSIDE_EXHAUST_HIGH=1.0,a.wav\r\nVS_OUTSIDE_ENGINE=2000,b.wav\r\nMaxRPM=9000\r\n";
        static const char scr[] = "if (a > 1) { play(\"x.wav\") }\r\n";
        static const char sh[] = "ps_1_1\ntex t0\nmov r0, t0\n";
        static const uint8_t png[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0};
        static const uint8_t jpg[] = {0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0xFF, 0xD9};
        static const uint8_t gmt[64] = {1, 0, 0, 0};
        /* the whole files' readers: a scene with a view, a light, an instance and its mesh, a group; an AIW's header,
           waypoints, a grid slot and a pit; a cockpit information file; a mod's two shaders in one text */
        static const char scn[] =
            "View=mainview\n{\n  Clear=False\n  Color=(0,0,0)\n  Size=(1.00, 1.00)\n  Center=(0.50, 0.50)\n  ClipPlanes=(0.1, 2000)\n}\n"
            "Light=Sun\n{\n  Type=Directional\n  Dir=(0.5, -0.8, 0.2)\n  Color=(255, 255, 255)\n}\nFog=(Linear, 100, 1000, 0, 0, 0)\n"
            "SearchPath=.\nMASFile=fuzz.mas\nInstance=track\n{\n  Moveable=False\n  MeshFile=track.gmt CollTarget=True HATTarget=True "
            "LODIn=(0.0) LODOut=(500.0)\n  VisGroups=(1)\n}\nInstance=ROTATE1\n{\n  Moveable=True\n  MeshFile=fan.gmt\n}\n"
            "IncludeFile=other.scn\n";
        static const char aiw[] =
            "[Waypoint]\ntrackstate=0\nlap_length=1000.0\nsector1=300.0\nsector2=600.0\npitlanes=1\nwaypointspan=5.0\n"
            "wp_pos=(0.0,0.0,0.0)\nwp_perp=(1.0,0.0,0.0)\nwp_normal=(0.0,1.0,0.0)\nwp_vect=(0.0,0.0,5.0)\nwp_width=(5.0,5.0,7.0,7.0)\n"
            "wp_dwidth=(5.0,5.0,7.0,7.0)\nwp_path=(0.0,0.0)\nwp_lockedAlpha=(0)\nwp_score=(0,0.0)\nwp_branchID=(0)\n"
            "wp_pos=(0.0,0.0,5.0)\nwp_perp=(1.0,0.0,0.0)\nwp_vect=(0.0,0.0,5.0)\nwp_width=(5.0,5.0,7.0,7.0)\nwp_score=(0,5.0)\n"
            "[Grid]\nGridIndex=0\nPos=(0.0,0.0,10.0)\nOri=(0.0,0.0,0.0)\n[Pits]\nTeamIndex=0\nPitIndex=0\nPos=(5.0,0.0,0.0)\n";
        static const char ck[] =
            "Eyepoint=(0.0, 0.8, -0.2)\nMirrorPos=(0.0, 1.0, 0.4)\nRPMLED=RPM_LED\nRelativeTachometer=1\nSpeedometerFont=gauge_font\n"
            "SpeedometerScale=(1.0, 1.0)\nSpeedometerAlphaColor=(255, 255, 255, 255)\nTachometer=(0.0, 0.0, 270.0)\n";
        static const char hl[] =
            "float4x4 WorldViewProj : register(c0);\nsampler2D Diffuse : register(s0);\nstruct VS_OUT { float4 pos : POSITION; float2 uv : "
            "TEXCOORD0; };\n#if FUZZ\nVS_OUT vs_main(float4 pos : POSITION, float2 uv : TEXCOORD0) { VS_OUT o; o.pos = mul(pos, "
            "WorldViewProj); o.uv = uv; return o; }\n#endif\nfloat4 ps_main(float2 uv : TEXCOORD0) : COLOR { return tex2D(Diffuse, uv); }\n";
        seed(F_SCN, scn, sizeof(scn) - 1);
        seed(F_AIW, aiw, sizeof(aiw) - 1);
        seed(F_COCKPIT, ck, sizeof(ck) - 1);
        seed(F_HLSL, hl, sizeof(hl) - 1);
        /* found by the CI's libFuzzer on 4 December 2026: an #if whose arithmetic overflows a long (game/hlsl.c pp_add), and
           the smallest long divided by -1 */
        {
            static const char ov[] = "#if - 9999999999999999998 - 9999999999999999\n#endif\n#if (0 - 9999999999999999999 - 1) / -1\n"
                                     "#endif\n#if (0 - 9999999999999999999 - 1) % -1\n#endif\nfloat4 main() : COLOR { return 0; }\n";
            seed(F_HLSL, ov, sizeof(ov) - 1);
        }
        seed(F_SFX, sfx, sizeof(sfx) - 1);
        seed(F_SCRIPT, scr, sizeof(scr) - 1);
        /* found by the CI's libFuzzer on 4 December 2026: a number too large for an int where the AIW reader takes one
           (game/track.c parse_aiw, game/ai.c) */
        {
            static const char big[] = "pitlanes=1e30\n[Waypoint]\nlat=(1e30, 0, 0)\n";
            seed(F_AIW, big, sizeof(big) - 1);
        }
        /* found by the CI's libFuzzer on 4 December 2026: a block opened by a node without a name at the text's end, which
           made the script's reader step past the zero (game/sndfmt.c parse_nodes) */
        seed(F_SCRIPT, "{\n\n", 3);
        seed(F_ASM, sh, sizeof(sh) - 1);
        seed(F_PNG, png, sizeof(png));
        seed(F_JPG, jpg, sizeof(jpg));
        seed(F_GMT, gmt, sizeof(gmt));
        {
            static const char st[] = "OpenRFactorThemeData 1\nwindows 9\nx=10;y=20\nnote 5\n\xc3\xa9t\xc3\xa9\nhelp-closed 1\n1\n";
            seed(F_STORE, st, sizeof(st) - 1);
        }
        {
            /* A deflated file: "Open-rFactor " 40 times (520 bytes) in 20; a trapped one: 100000 zeros in 114 bytes
               announced as 4096; a stored one. */
            static const uint8_t ok8[] = {1, 0x08, 0x02, 0, 0, 7, 0xf3, 0x2f, 0x48, 0xcd, 0xd3, 0x2d, 0x72, 0x4b, 0x4c, 0x2e,
                                          0xc9, 0x2f, 0x52, 0xf0, 0x1f, 0xe5, 0x8c, 0x54, 0x0e, 0x00};
            static const uint8_t st0[] = {0, 0, 0, 0, 0, 5, 'h', 'e', 'l', 'l', 'o'};
            uint8_t bomb[6 + 114];
            static const char hex[] = "edc13101000000c2a0f54f6d0d0fa0000000000000000000000000000000000000000000000000000000000000000000"
                                      "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
                                      "000000000000000000000000000000805703";
            size_t i;
            bomb[0] = 1, bomb[1] = 0x00, bomb[2] = 0x10, bomb[3] = 0, bomb[4] = 0, bomb[5] = 11;
            for (i = 0; i < 114; i++) {
                unsigned v;
                sscanf(hex + 2 * i, "%2x", &v);
                bomb[6 + i] = (uint8_t)v;
            }
            seed(F_WIRE, ok8, sizeof(ok8));
            {
                /* a zip of two stored members "a.txt" ("hello") and "b/c.ini" ("x=1"), its directory, its end */
                static const uint8_t zip2[] = {
                    0x50, 0x4b, 0x03, 0x04, 20, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0x86, 0xa6, 0x10, 0x36, 5, 0, 0, 0, 5, 0, 0, 0, 5, 0, 0, 0,
                    'a', '.', 't', 'x', 't', 'h', 'e', 'l', 'l', 'o',
                    0x50, 0x4b, 0x03, 0x04, 20, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0x7b, 0x47, 0xa8, 0x2e, 3, 0, 0, 0, 3, 0, 0, 0, 7, 0, 0, 0,
                    'b', '/', 'c', '.', 'i', 'n', 'i', 'x', '=', '1',
                    0x50, 0x4b, 0x01, 0x02, 20, 0, 20, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0x86, 0xa6, 0x10, 0x36, 5, 0, 0, 0, 5, 0, 0, 0, 5, 0,
                    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'a', '.', 't', 'x', 't',
                    0x50, 0x4b, 0x01, 0x02, 20, 0, 20, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0x7b, 0x47, 0xa8, 0x2e, 3, 0, 0, 0, 3, 0, 0, 0, 7, 0,
                    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 40, 0, 0, 0, 'b', '/', 'c', '.', 'i', 'n', 'i',
                    0x50, 0x4b, 0x05, 0x06, 0, 0, 0, 0, 2, 0, 2, 0, 104, 0, 0, 0, 80, 0, 0, 0, 0, 0};
                seed(F_ZIP, zip2, sizeof(zip2));
            }
            {
                /* a server's copy's notes: an archive's (its folder named by its directory's SHA-256) and an item's
                   files' (CRLF, the server not known) */
                static const char note[] =
                    "; a comment\n[Server copy]\nVersion=1\nKind=archive\nKey=0102030405060708\nArchive=My_Mod.zip\nSize=12345\n"
                    "Directory SHA-256=0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20\n"
                    "Server=Test server (127.0.0.1:34297)\nDownloaded=2026-12-05 10:00:00 UTC\nLast read=2026-12-05 11:30:00 UTC\n";
                static const char item[] =
                    "[Server copy]\r\nVersion=1\r\nKind=files\r\nKey=00112233aabbccdd\r\nArchive=SSTR_cars (downloaded).zip\r\n"
                    "Size=4096\r\nDirectory SHA-256=ffeeddccbbaa99887766554433221100ffeeddccbbaa99887766554433221100\r\nServer=\r\n"
                    "Downloaded=2024-02-29 23:59:59 UTC\r\nLast read=2026-01-01 00:00:00 UTC\r\n";
                seed(F_NOTE, note, sizeof(note) - 1);
                seed(F_NOTE, item, sizeof(item) - 1);
            }
            seed(F_WIRE, st0, sizeof(st0));
            seed(F_WIRE, bomb, sizeof(bomb));
        }
    }
}

static size_t mutate(const Seed *s, uint8_t *out, size_t cap) {
    size_t n = s->n < cap ? s->n : cap;
    int k, m = 1 + (int)(rnd() % 8);
    memcpy(out, s->d, n);
    for (k = 0; k < m; k++) {
        switch (rnd() % 7) {
        case 0: if (n) out[rnd() % n] ^= (uint8_t)(1u << (rnd() % 8)); break;
        case 1: if (n) out[rnd() % n] = (uint8_t)rnd(); break;
        case 2: if (n) n = rnd() % n; break;
        case 3: { int e = (int)(rnd() % 256); while (e-- > 0 && n < cap) out[n++] = (uint8_t)rnd(); break; }
        case 4: if (n >= 4) { size_t i = rnd() % (n - 3); le32(out + i, rnd() % 3 == 0 ? 0xFFFFFFFFu : rnd()); } break;
        case 5: if (n) out[rnd() % n] = 0; break;
        case 6: if (n > 1) { size_t a = rnd() % n, b = rnd() % n; uint8_t t = out[a]; out[a] = out[b]; out[b] = t; } break;
        }
    }
    return n;
}

#ifdef _WIN32
/* A fault's place (a stopped run's file and the program's map point to the function): the address less the module's. */
static LONG WINAPI fault_said(EXCEPTION_POINTERS *e) {
    fprintf(stderr, "filefuzz: fault 0x%08lx at +0x%llx of the program\n", (unsigned long)e->ExceptionRecord->ExceptionCode,
            (unsigned long long)((uintptr_t)e->ExceptionRecord->ExceptionAddress - (uintptr_t)GetModuleHandleA(0)));
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int main(int argc, char **argv) {
    double secs = argc > 2 ? atof(argv[2]) : 10.0;
    unsigned seedv = argc > 3 ? (unsigned)atoi(argv[3]) : (unsigned)time(0);
    int only = argc > 4 ? atoi(argv[4]) : -1; /* one target only (its number in k_names' order) */
    static uint8_t buf[1 << 22];
    clock_t t0 = clock();
    int k;
    if (argc < 2 || strcmp(argv[1], "run") != 0) {
        printf("filefuzz run SECONDS [SEED]\n");
        return 2;
    }
    g_rng = seedv;
    setvbuf(stdout, 0, _IONBF, 0);
#ifdef _WIN32
    AddVectoredExceptionHandler(1, fault_said);
#endif
    guard_init();
    if (!getenv("FILEFUZZ_FILES_ONLY")) seeds();
    printf("filefuzz: seed %u, %.0f s\n", seedv, secs);
    /* Files given after the target (their own copies of a game's files, read here, never kept): each by its extension, a
       MAS's first GMT, DDS and TGA members as seeds too. */
    for (k = 5; k < argc; k++) {
        const char *e = strrchr(argv[k], '.');
        FILE *f = fopen(argv[k], "rb");
        long sz;
        uint8_t *d;
        int t = -1;
        if (!f || !e) continue;
        fseek(f, 0, SEEK_END);
        sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        d = malloc((size_t)sz + 1);
        if (fread(d, 1, (size_t)sz, f) != (size_t)sz) sz = 0;
        fclose(f);
        if (!_stricmp_port(e, ".mas")) t = F_MAS;
        else if (!_stricmp_port(e, ".gmt")) t = F_GMT;
        else if (!_stricmp_port(e, ".dds")) t = F_DDS;
        else if (!_stricmp_port(e, ".tga")) t = F_TGA;
        else if (!_stricmp_port(e, ".bmp")) t = F_BMP;
        else if (!_stricmp_port(e, ".jpg")) t = F_JPG;
        else if (!_stricmp_port(e, ".png")) t = F_PNG;
        else if (!_stricmp_port(e, ".wav")) t = F_WAV;
        else if (!_stricmp_port(e, ".sfx")) t = F_SFX;
        else if (!_stricmp_port(e, ".scn")) t = F_SCN;
        else if (!_stricmp_port(e, ".aiw")) t = F_AIW;
        else if (!_stricmp_port(e, ".vsh") || !_stricmp_port(e, ".psh") || !_stricmp_port(e, ".fx") || !_stricmp_port(e, ".hlsl")) t = F_HLSL;
        else if (!_stricmp_port(e, ".ini") && (strstr(argv[k], "ockpit") || strstr(argv[k], "OCKPIT"))) t = F_COCKPIT;
        if (t == F_MAS && sz >= 0x120) {
            uint32_t cnt = (uint32_t)d[20] | ((uint32_t)d[21] << 8) | ((uint32_t)d[22] << 16) | ((uint32_t)d[23] << 24), i;
            int got_gmt = 0, got_dds = 0, got_tga = 0;
            for (i = 0; i < cnt && 0x20 + (size_t)(i + 1) * 0x100 <= (size_t)sz; i++) {
                char name[120];
                uint8_t *m = 0;
                size_t msz = 0;
                const char *me;
                if (!mas_member_name(d + 0x20 + i * 0x100, name, sizeof(name), 0)) continue;
                me = strrchr(name, '.');
                if (!me) continue;
                if ((!_stricmp_port(me, ".gmt") && got_gmt < 3) || (!_stricmp_port(me, ".dds") && got_dds < 2) || (!_stricmp_port(me, ".tga") && got_tga < 2)) {
                    if (mas_extract(d, (size_t)sz, name, &m, &msz) && msz < (1u << 20)) {
                        int mt = !_stricmp_port(me, ".gmt") ? F_GMT : !_stricmp_port(me, ".dds") ? F_DDS : F_TGA;
                        seed(mt, m, msz);
                        if (mt == F_GMT) got_gmt++;
                        else if (mt == F_DDS) got_dds++;
                        else got_tga++;
                    }
                    free(m);
                }
            }
        }
        if (t >= 0 && sz > 0) seed(t, d, (size_t)sz);
        free(d);
    }
    printf("filefuzz: %d seeds\n", g_seeds);
    for (k = 0; k < g_seeds; k++) {
        if (getenv("FILEFUZZ_TRACE")) printf("filefuzz: seed %d, target %s\n", k, k_names[g_seed[k].t]);
        g_ok[g_seed[k].t] += (unsigned long)one(g_seed[k].t, guarded(g_seed[k].d, g_seed[k].n), g_seed[k].n);
        g_runs[g_seed[k].t]++;
    }
    while ((double)(clock() - t0) / CLOCKS_PER_SEC < secs) {
        const Seed *s = &g_seed[rnd() % (unsigned)g_seeds];
        if (only >= 0 && s->t != only) continue;
        size_t n;
        if (rnd() % 16 == 0) {
            n = rnd() % 2048;
            for (k = 0; k < (int)n; k++) buf[k] = (uint8_t)rnd();
        } else {
            n = mutate(s, buf, sizeof(buf));
        }
        if (only >= 0 && getenv("FILEFUZZ_KEEP")) {
            /* Each input of the target written first: after a fault, the file holds it. */
            FILE *f = fopen(getenv("FILEFUZZ_KEEP"), "wb");
            if (f) fwrite(buf, 1, n, f), fclose(f);
        }
        g_ok[s->t] += (unsigned long)one(s->t, guarded(buf, n), n);
        g_runs[s->t]++;
    }
    for (k = 0; k < F_COUNT; k++) printf("  %-16s %9lu inputs, %8lu accepted\n", k_names[k], g_runs[k], g_ok[k]);
    return 0;
}
#endif
