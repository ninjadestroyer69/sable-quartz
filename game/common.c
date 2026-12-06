/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "common.h"
#include "lang.h"

/* The heap is the platform's (plat.h): its size (one block on the Vita, which nothing else can lend to; 0 where the
   system sets none), what is in use, the large-block space; the floor is the port's choice PORT_HEAP_FLOOR (port.h,
   4 MiB on the Vita, 0 on the PC). The PC harness (PHYS_HARNESS) has no platform: nothing measured, no floor, as
   before. */
#ifndef PHYS_HARNESS
#include "plat.h"
#endif
/* ~Rain Tyre Name (lang_compound): the harness links port.c too (its physics reads port.h). */
#include "port.h"

static void (*g_mem_log)(const char *what, size_t bytes, int kind);
static void *g_mem_reserve;
static unsigned g_mem_fails;

void mem_set_log(void (*fn)(const char *what, size_t bytes, int kind)) {
    g_mem_log = fn;
}

void mem_fail(const char *what, size_t bytes) {
    g_mem_fails++;
    if (g_mem_log) g_mem_log(what, bytes, 0);
}

unsigned mem_fail_count(void) {
    return g_mem_fails;
}

void mem_reserve(size_t bytes) {
    if (!g_mem_reserve && bytes) g_mem_reserve = malloc(bytes);
}

size_t mem_heap_size(void) {
#ifndef PHYS_HARNESS
    return plat_heap_size();
#else
    return 0;
#endif
}

size_t mem_heap_used(void) {
#ifndef PHYS_HARNESS
    return plat_heap_used();
#else
    return 0;
#endif
}

size_t mem_floor(void) {
#ifndef PHYS_HARNESS
    return (size_t)port_fixed(PORT_HEAP_FLOOR);
#else
    return 0;
#endif
}

static int above_floor(size_t size) {
#ifndef PHYS_HARNESS
    size_t used, all = mem_heap_size();
    /* A heap of no fixed size (the PC): nothing to keep. */
    if (!all) return 1;
    used = mem_heap_used();
    return used < all && all - used >= size + mem_floor();
#else
    (void)size;
    return 1;
#endif
}

/* malloc through a pointer the compiler cannot see through: it removes a malloc whose block is only freed, and the
   test below would always say yes. */
static void *(*volatile g_probe_malloc)(size_t) = malloc;

int mem_room(size_t size) {
    void *ptr;
    if (!above_floor(size)) return 0;
    /* In one piece: the free room may be in holes. */
    ptr = g_probe_malloc(size ? size : 1);
    if (!ptr) return 0;
    free(ptr);
    return 1;
}

void *mem_large(size_t size) {
#ifndef PHYS_HARNESS
    return plat_large_malloc(size);
#else
    return malloc(size ? size : 1);
#endif
}

static int (*g_mem_relief)(size_t size);
static int g_mem_need;

void mem_set_relief(int (*fn)(size_t size)) {
    g_mem_relief = fn;
}

void mem_need(int on) {
    g_mem_need = on;
}

/* A block for game geometry: the reserve, then whatever the relief function can give up, before a refusal. */
static void *must_block(void *old, size_t size, const char *what) {
    void *ptr = old ? realloc(old, size) : malloc(size);
    if (!ptr && g_mem_reserve) {
        free(g_mem_reserve);
        g_mem_reserve = 0;
        if (g_mem_log) g_mem_log(what, size, 1);
        ptr = old ? realloc(old, size) : malloc(size);
    }
    while (!ptr && g_mem_relief && g_mem_relief(size)) {
        ptr = old ? realloc(old, size) : malloc(size);
    }
    if (!ptr) mem_fail(what, size);
    return ptr;
}

void *mem_must(size_t size, const char *what) {
    return must_block(0, size ? size : 1, what);
}

void *mem_must_realloc(void *ptr, size_t size, const char *what) {
    return must_block(ptr, size ? size : 1, what);
}

void *mem_try(size_t size, const char *what) {
    void *ptr;
    if (g_mem_need) return must_block(0, size ? size : 1, what);
    ptr = size >= (64u << 10) && !above_floor(size) ? 0 : malloc(size ? size : 1);
    if (!ptr) mem_fail(what, size);
    return ptr;
}

/* The heap refused a block that must be had: the reserve goes back to the heap and the request is made again. */
static void *last_resort(void *old, size_t size) {
    void *ptr = 0;
    g_mem_fails++;
    if (g_mem_reserve) {
        free(g_mem_reserve);
        g_mem_reserve = 0;
        if (g_mem_log) g_mem_log("a block that must be had", size, 1);
        ptr = old ? realloc(old, size) : malloc(size);
    }
    if (!ptr) {
        if (g_mem_log) g_mem_log("a block that must be had", size, 2);
        abort();
    }
    return ptr;
}

void *xmalloc(size_t size) {
    void *ptr = malloc(size ? size : 1);
    if (!ptr) {
        ptr = last_resort(0, size ? size : 1);
    }
    return ptr;
}

void *xrealloc(void *ptr, size_t size) {
    void *next = realloc(ptr, size ? size : 1);
    if (!next) {
        next = last_resort(ptr, size ? size : 1);
    }
    return next;
}

/* The game's translation (lang.h): lang.c installs the dictionary's lookup; a program without it (the physics harness)
   keeps the English key. */
static const char *(*g_lang_lookup)(const char *key);

void lang_set_lookup(const char *(*lookup)(const char *key)) {
    g_lang_lookup = lookup;
}

const char *lang_tr(const char *key) {
    return key && g_lang_lookup ? g_lang_lookup(key) : key;
}

/* The name of the dictionary's file (lang.c), for lang_compound. */
static char g_lang_file[64];

void lang_set_file(const char *name) {
    const char *b = name ? name : "";
    const char *s;
    for (s = b; *s; s++) {
        if (*s == '/' || *s == '\\') b = s + 1;
    }
    str_copy(g_lang_file, sizeof(g_lang_file), b);
}

const char *lang_file(void) {
    return g_lang_file;
}

/* ~Rain Tyre Name (port.h): the game's rain compound by one word of the dictionary's language, where the game's
   dictionaries give a phrase for "Wet Compound" (French "Type pour pluie", Italian "Mescola Da Bagnato"...). The
   language is the dictionary file's (the game's eight: its name starts with the language); the word is that
   dictionary's own text for "Raining" where it is a noun (Pluie, Regen, Pioggia, Chuva, Dest: the Czech dictionary
   writes it without accents), else the noun (Spanish Lluvia: its "Raining" is Lloviendo; English Rain). Another
   dictionary keeps its text for "Wet Compound"; one without that text is English. Any other compound name goes
   through the dictionary as the game's (lang_tr). */
const char *lang_compound(const char *name) {
    static const struct {
        const char *file, *word;
    } k_word[] = {
        {"French", "Pluie"},   {"Deutsch", "Regen"},   {"German", "Regen"}, {"Italian", "Pioggia"},
        {"Spanish", "Lluvia"}, {"Portuguese", "Chuva"}, {"Czech", "Dest"},   {"English", "Rain"},
    };
    const char *t;
    size_t i;
    if (!name || strcasecmp(name, "Wet Compound") != 0 || !port_on(PORT_RAIN_TYRE_NAME)) return lang_tr(name);
    for (i = 0; i < sizeof(k_word) / sizeof(k_word[0]); i++) {
        if (strncasecmp(g_lang_file, k_word[i].file, strlen(k_word[i].file)) == 0) return k_word[i].word;
    }
    t = lang_tr(name);
    return strcmp(t, name) == 0 ? "Rain" : t;
}

/* The Windows page 1252 from 0x80 to 0x9F (its other bytes are Latin-1's); the five holes keep their own value. */
static const unsigned short k_1252_80[32] = {
    0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D, 0x017D, 0x8F,
    0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D, 0x017E, 0x0178,
};

/* 1 when the n bytes are valid UTF-8. */
static int utf8_valid(const unsigned char *s, size_t n) {
    size_t i = 0, j, k;
    while (i < n) {
        unsigned c = s[i];
        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF) k = 1;
        else if (c >= 0xE0 && c <= 0xEF) k = 2;
        else if (c >= 0xF0 && c <= 0xF4) k = 3;
        else return 0;
        for (j = 1; j <= k; j++) {
            if (i + j >= n || (s[i + j] & 0xC0) != 0x80) return 0;
        }
        i += k + 1;
    }
    return 1;
}

const char *path_to_system(const char *in, char *buf, size_t cap) {
    const unsigned char *p = (const unsigned char *)in, *q;
    size_t n = 0;
    if (!in) return in;
    for (q = p; *q && *q < 0x80; q++) {
    }
    if (!*q || cap == 0) return in;
    while (*p && n + 1 < cap) {
        size_t len = 0;
        while (p[len] && p[len] != '/' && p[len] != '\\') len++;
        if (utf8_valid(p, len)) {
            if (n + len >= cap) len = cap - 1 - n;
            memcpy(buf + n, p, len);
            n += len;
        } else {
            char seg[PATH_CAP_SEG], out[PATH_CAP_SEG * 3];
            size_t m = len < sizeof(seg) - 1 ? len : sizeof(seg) - 1, o;
            memcpy(seg, p, m);
            seg[m] = 0;
            str_ansi_to_utf8(seg, out, sizeof(out));
            o = strlen(out);
            if (n + o >= cap) o = cap - 1 - n;
            memcpy(buf + n, out, o);
            n += o;
        }
        p += len;
        if (*p && n + 1 < cap) buf[n++] = (char)*p++;
    }
    buf[n] = 0;
    return buf;
}

void name_from_system(char *name, size_t cap) {
    const unsigned char *p = (const unsigned char *)name;
    char out[PATH_CAP_SEG];
    size_t n = 0, len;
    for (len = 0; p[len] && p[len] < 0x80; len++) {
    }
    if (!p[len]) return;
    len = strlen(name);
    if (!utf8_valid(p, len)) return;
    while (*p) {
        unsigned u;
        int b = -1, i;
        if (*p < 0x80) {
            u = *p++;
        } else if (*p < 0xE0) {
            u = ((unsigned)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else if (*p < 0xF0) {
            u = ((unsigned)(p[0] & 0x0F) << 12) | ((unsigned)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        } else {
            return; /* outside the page: the name stays as the system gives it */
        }
        if (u < 0x80 || (u >= 0xA0 && u <= 0xFF)) b = (int)u;
        for (i = 0; b < 0 && i < 32; i++) {
            if (k_1252_80[i] == u) b = 0x80 + i;
        }
        if (b < 0 || n + 1 >= sizeof(out)) return;
        out[n++] = (char)b;
    }
    out[n] = 0;
    str_copy(name, cap, out);
}

void str_ansi_to_utf8(const char *in, char *out, size_t cap) {
    const unsigned char *p = (const unsigned char *)(in ? in : "");
    size_t n = 0;
    if (cap == 0) return;
    for (; *p; p++) {
        unsigned u = *p < 0x80 ? *p : *p < 0xA0 ? k_1252_80[*p - 0x80] : *p;
        unsigned char b[3];
        size_t k = 0, i;
        if (u < 0x80) {
            b[k++] = (unsigned char)u;
        } else if (u < 0x800) {
            b[k++] = (unsigned char)(0xC0 | (u >> 6));
            b[k++] = (unsigned char)(0x80 | (u & 0x3F));
        } else {
            b[k++] = (unsigned char)(0xE0 | (u >> 12));
            b[k++] = (unsigned char)(0x80 | ((u >> 6) & 0x3F));
            b[k++] = (unsigned char)(0x80 | (u & 0x3F));
        }
        if (n + k >= cap) break;
        for (i = 0; i < k; i++) out[n++] = (char)b[i];
    }
    out[n] = 0;
}

char *xstrdup(const char *text) {
    size_t len = strlen(text);
    char *copy = xmalloc(len + 1);
    memcpy(copy, text, len + 1);
    return copy;
}

/* The C locale's: the ASCII letters only, every other byte as it is (the game's _strupr and _stricmp while no
   dictionary sets a locale, spec_shared 2.4), the same on both machines whatever the C library. */
void str_tolower(char *text) {
    for (; *text; text++) {
        if (*text >= 'A' && *text <= 'Z') *text = (char)(*text - 'A' + 'a');
    }
}

/* Page 1252's bytes from 0x80 put in capitals as Windows' file systems compare names (their upcase tables, from the
   Unicode letters: a loose file the game opens through the ANSI calls): 0xE0 to 0xFE but 0xF7 (a grave to thorn but
   the division sign), 0x9A, 0x9C, 0x9E and 0xFF (s caron, oe, z caron, y diaeresis); micro, f hook and sharp s have
   no capital in the page. spec_shared 2.3. */
static const unsigned char k_fs_upper_80[128] = {
    0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
    0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x8A, 0x9B, 0x8C, 0x9D, 0x8E, 0x9F,
    0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
    0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF,
    0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
    0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
    0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
    0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xF7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0x9F,
};

unsigned name_fs_upper(unsigned c) {
    c &= 0xFFu;
    if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
    return c >= 0x80 ? k_fs_upper_80[c - 0x80] : c;
}

int name_fs_cmp(const char *a, const char *b) {
    const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;
    unsigned x, y;
    do {
        x = name_fs_upper(*p++);
        y = name_fs_upper(*q++);
    } while (x && x == y);
    return (int)x - (int)y;
}

void str_copy(char *dst, size_t dst_size, const char *src) {
    size_t i = 0;
    if (dst_size == 0) {
        return;
    }
    if (!src) {
        dst[0] = 0;
        return;
    }
    while (src[i] && i + 1 < dst_size) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

float game_kph_ms(float kph) {
    return (float)((double)kph * 0.2777777777777778);
}

int str_eq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    return strcmp(a, b) == 0;
}

char *str_trim(char *text) {
    char *end;
    while (*text && isspace((unsigned char)*text)) {
        text++;
    }
    if (*text == 0) {
        return text;
    }
    end = text + strlen(text) - 1;
    while (end > text && isspace((unsigned char)*end)) {
        *end-- = 0;
    }
    return text;
}
