/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lang.h"

#include "common.h"
#include "fsutil.h"
#include "plat.h"
#include "rfm.h"

#include <strings.h>

/* The game's language dictionary (spec_langue ; landmarks sub_51EB00 the load, sub_51E830 a line, sub_51E640 an entry,
   sub_51EA10 the lookup, sub_41A5E0 its neighbour). One table: entries kept in the file's order, then sorted by the C
   library's quicksort of the game (Visual C++ 2005, spec_langue 1.6), looked up by the game's binary search. */

typedef struct LangEntry {
    const char *key, *text;
} LangEntry;

static LangEntry *g_entry;
static int g_count;
static char *g_arena; /* every key and text, each with its 0 */
static size_t g_arena_size;
static char g_locale[64];
static int g_locale_cp; /* 0: the C locale's rules; 1252 or 1250 */
static long g_lookups;
static char g_test_file[128]; /* test word "langdic=" */

/* ---- the C library's sort of the game (spec_langue 1.6): its order decides which of two equal keys the search finds ---- */

static int key_cmp(const LangEntry *a, const LangEntry *b) {
    const unsigned char *p = (const unsigned char *)a->key, *q = (const unsigned char *)b->key;
    while (*p && *p == *q) {
        p++;
        q++;
    }
    return (int)*p - (int)*q;
}

static void swap_entry(LangEntry *a, LangEntry *b) {
    LangEntry t;
    if (a == b) return;
    t = *a;
    *a = *b;
    *b = t;
}

/* Eight entries or fewer: the greatest from the left (an equal one does not take its place) goes last, again without
   the last. */
static void crt_short_sort(LangEntry *lo, LangEntry *hi) {
    while (hi > lo) {
        LangEntry *p, *max = lo;
        for (p = lo + 1; p <= hi; p++) {
            if (key_cmp(p, max) > 0) max = p;
        }
        swap_entry(max, hi);
        hi--;
    }
}

static void crt_qsort(LangEntry *base, int n) {
    LangEntry *lo_stk[30], *hi_stk[30];
    LangEntry *lo, *hi;
    int sp = 0;
    if (n < 2) return;
    lo = base;
    hi = base + n - 1;
    for (;;) {
        int size = (int)(hi - lo) + 1;
        if (size <= 8) {
            crt_short_sort(lo, hi);
        } else {
            LangEntry *mid = lo + size / 2, *a = lo, *b = hi;
            /* Median of three. */
            if (key_cmp(lo, mid) > 0) swap_entry(lo, mid);
            if (key_cmp(lo, hi) > 0) swap_entry(lo, hi);
            if (key_cmp(mid, hi) > 0) swap_entry(mid, hi);
            /* The partition around the entry at mid, which follows the pivot when it is swapped. */
            for (;;) {
                if (mid > a) {
                    do {
                        a++;
                    } while (a < mid && key_cmp(a, mid) <= 0);
                }
                if (mid <= a) {
                    do {
                        a++;
                    } while (a <= hi && key_cmp(a, mid) <= 0);
                }
                do {
                    b--;
                } while (b > mid && key_cmp(b, mid) > 0);
                if (b < a) break;
                swap_entry(a, b);
                if (mid == b) mid = a;
            }
            /* The entries equal to the pivot left of a are skipped. */
            b++;
            if (mid < b) {
                do {
                    b--;
                } while (b > mid && key_cmp(b, mid) == 0);
            }
            if (mid >= b) {
                do {
                    b--;
                } while (b > lo && key_cmp(b, mid) == 0);
            }
            /* The larger part waits on the stack (equal sizes: the left one), the other goes on. */
            if (b - lo >= hi - a) {
                if (lo < b) {
                    lo_stk[sp] = lo;
                    hi_stk[sp] = b;
                    sp++;
                }
                if (a < hi) {
                    lo = a;
                    continue;
                }
            } else {
                if (a < hi) {
                    lo_stk[sp] = a;
                    hi_stk[sp] = hi;
                    sp++;
                }
                if (lo < b) {
                    hi = b;
                    continue;
                }
            }
        }
        if (--sp < 0) return;
        lo = lo_stk[sp];
        hi = hi_stk[sp];
    }
}

/* ---- lookup (sub_51EA10) ---- */

static const LangEntry *find(const char *key) {
    int lo = 0, hi = g_count;
    LangEntry probe;
    probe.key = key;
    while (lo < hi) {
        int m = (lo + hi) >> 1, c = key_cmp(&probe, &g_entry[m]);
        if (c == 0) return &g_entry[m];
        if (c > 0) lo = m + 1;
        else hi = m;
    }
    return 0;
}

static const char *lookup(const char *key) {
    const LangEntry *e = find(key);
    g_lookups++;
    return e ? e->text : key;
}

long lang_lookups_take(void) {
    long n = g_lookups;
    g_lookups = 0;
    return n;
}

/* ---- reading (sub_51EB00, sub_60FD90, sub_51E830, sub_51E640) ---- */

typedef struct LineReader {
    const unsigned char *data;
    size_t size, at;
} LineReader;

/* One line of the game's reader: 255 bytes at most, up to the '\n' included, then a 0; the bytes of the buffer past it
   keep those of the longer lines before (the buffer is cleared once a load). 0 when nothing is left. */
static int read_line(LineReader *r, char *buf) {
    int n = 0;
    if (r->at >= r->size) return 0;
    while (n < 255 && r->at < r->size) {
        char c = (char)r->data[r->at++];
        buf[n++] = c;
        if (c == '\n') break;
    }
    buf[n] = 0;
    return 1;
}

/* A line cut at "//", at '\n', at '\r'; key from the first quote left of the first '=' to the next quote or the '=';
   text from the first quote within 256 bytes from the '=' to the next quote, within the same 256 bytes. buf is the
   reader's 512-byte buffer (the search may run into what earlier lines left there, as the game's does). */
static int parse_line(char *buf, char *key, char *text) {
    char *p, *eq, *q;
    int n;
    key[0] = text[0] = 0;
    if ((p = strstr(buf, "//")) != 0) *p = 0;
    if ((p = strchr(buf, '\n')) != 0) *p = 0;
    if ((p = strchr(buf, '\r')) != 0) *p = 0;
    if (!buf[0]) return 0;
    eq = strchr(buf, '=');
    if (!eq) return 1;
    for (q = buf; q < eq && *q != '"'; q++) {
    }
    if (q < eq) {
        n = 0;
        for (p = q + 1; p != eq && *p != '"'; p++) key[n++] = *p;
        key[n] = 0;
    }
    for (q = eq; q < eq + 256 && *q != '"'; q++) {
    }
    if (q < eq + 256) {
        n = 0;
        for (p = q + 1; p != eq + 256 && *p != '"'; p++) text[n++] = *p;
        text[n] = 0;
    }
    return 1;
}

static void clear_table(void) {
    free(g_entry);
    free(g_arena);
    g_entry = 0;
    g_arena = 0;
    g_count = 0;
    g_arena_size = 0;
    g_locale[0] = 0;
    g_locale_cp = 0;
}

/* The locale a dictionary names (setlocale(LC_CTYPE, ...) in the game): the code page of the Windows names the port
   knows; 0 for "C", an unknown name (the C library refuses it: the C locale stays) or a page the port has no table for. */
static int locale_code_page(const char *name, int *known) {
    static const char *const k_1252[] = {
        "american", "english", "english-us", "english-usa", "english-uk", "english-can", "english-aus", "english-nz",
        "english-ire", "enu", "eng", "ena", "enc", "enz", "eni", "french", "french-belgian", "french-canadian",
        "french-swiss", "fra", "frb", "frc", "frs", "german", "german-swiss", "german-austrian", "deu", "des", "dea",
        "italian", "italian-swiss", "ita", "its", "spanish", "spanish-mexican", "spanish-modern", "esp", "esm", "esn",
        "portuguese", "portuguese-brazilian", "ptg", "ptb", "dutch", "dutch-belgian", "nld", "nlb", "danish", "dan",
        "norwegian", "norwegian-bokmal", "norwegian-nynorsk", "nor", "non", "swedish", "sve", "finnish", "fin",
        "icelandic", "isl",
    };
    static const char *const k_1250[] = {"czech", "csy", "hungarian", "hun", "polish", "plk", "slovak", "sky"};
    char lang[48];
    const char *dot = strchr(name, '.');
    size_t n = strcspn(name, "_.");
    size_t i;
    *known = 0;
    if (strcasecmp(name, "C") == 0) {
        *known = 1;
        return 0;
    }
    if (dot && dot[1]) {
        int cp = atoi(dot + 1);
        *known = cp == 1252 || cp == 1250;
        return *known ? cp : 0;
    }
    if (n >= sizeof(lang)) return 0;
    memcpy(lang, name, n);
    lang[n] = 0;
    for (i = 0; i < sizeof(k_1252) / sizeof(k_1252[0]); i++) {
        if (strcasecmp(lang, k_1252[i]) == 0) {
            *known = 1;
            return 1252;
        }
    }
    for (i = 0; i < sizeof(k_1250) / sizeof(k_1250[0]); i++) {
        if (strcasecmp(lang, k_1250[i]) == 0) {
            *known = 1;
            return 1250;
        }
    }
    return 0;
}

/* Reads one file (or nothing: 0) into the table, which is emptied first. */
static int load_bytes(const unsigned char *data, size_t size, void (*log)(const char *line)) {
    static char buf[512];
    char key[260], text[260];
    LineReader r;
    LangEntry *e = 0;
    size_t *koff = 0, *toff = 0;
    int cap = 0, n = 0, i;
    size_t used = 0, arena_cap = 0;
    char *arena = 0;
    clear_table();
    if (!data) return 0;
    memset(buf, 0, sizeof(buf));
    r.data = data;
    r.size = size;
    r.at = 0;
    while (read_line(&r, buf)) {
        size_t kl, tl;
        if (!parse_line(buf, key, text)) continue;
        /* An empty key or text, or a text equal to its key: no entry (sub_51E640). Else appended, doubles kept. */
        if (!key[0] || !text[0] || strcmp(key, text) == 0) continue;
        kl = strlen(key) + 1;
        tl = strlen(text) + 1;
        if (n == cap) {
            cap += 128;
            koff = xrealloc(koff, (size_t)cap * sizeof(*koff));
            toff = xrealloc(toff, (size_t)cap * sizeof(*toff));
        }
        if (used + kl + tl > arena_cap) {
            arena_cap = (used + kl + tl) * 2 + 4096;
            arena = xrealloc(arena, arena_cap);
        }
        memcpy(arena + used, key, kl);
        koff[n] = used;
        used += kl;
        memcpy(arena + used, text, tl);
        toff[n] = used;
        used += tl;
        n++;
    }
    if (n > 0) {
        g_arena = xrealloc(arena, used);
        g_arena_size = used;
        e = xmalloc((size_t)n * sizeof(*e));
        for (i = 0; i < n; i++) {
            e[i].key = g_arena + koff[i];
            e[i].text = g_arena + toff[i];
        }
        g_entry = e;
        g_count = n;
        crt_qsort(g_entry, g_count);
    } else {
        free(arena);
    }
    free(koff);
    free(toff);
    /* __OSC_LOCALE_STRING: setlocale(LC_CTYPE, its text) when the text is not empty. */
    {
        const LangEntry *loc = find("__OSC_LOCALE_STRING");
        if (loc && loc->text[0]) {
            int known;
            str_copy(g_locale, sizeof(g_locale), loc->text);
            g_locale_cp = locale_code_page(g_locale, &known);
            if (!known && log) {
                char line[160];
                snprintf(line, sizeof(line), "lang: locale \"%s\" not known to the port: the C locale's rules stay (ASCII)", g_locale);
                log(line);
            }
        }
    }
    return 1;
}

/* 1 when the file opened (an empty one too: the game's table then stays empty, no other file is tried). */
static int load_path(const char *path, void (*log)(const char *line)) {
    uint8_t *data = 0;
    size_t size = 0;
    FsStamp st;
    if (!path || !path[0]) return 0;
    if (!read_file(path, &data, &size)) {
        /* read_file refuses an empty file: it opens all the same. */
        if (fs_stamp(path, &st) && st.size == 0) {
            clear_table();
            return 1;
        }
        return 0;
    }
    load_bytes(data ? data : (const unsigned char *)"", data ? size : 0, log);
    free(data);
    return 1;
}

int lang_load_file(const char *path) {
    int ok = load_path(path, 0);
    if (!ok) clear_table();
    lang_set_file(ok ? path : "");
    lang_set_lookup(lookup);
    return ok;
}

/* A folder key as the game keeps it: given by a file and not empty, it ends with a backslash (sub_493A10). */
static void folder_key(const char *root, const char *key, const char *fallback, char *out, size_t cap) {
    size_t n;
    if (!rfm_config_value(root, key, fallback, out, cap)) return;
    n = strlen(out);
    if (n > 0 && out[n - 1] != '\\' && out[n - 1] != '/' && n + 1 < cap) {
        out[n] = '\\';
        out[n + 1] = 0;
    }
}

/* A path of the game (relative to its folder, backslashes, any case) as a file of the machine; 0 when it is none. */
static int game_file(const char *root, const char *rel, char *out, size_t cap) {
    return root && rel[0] && resolve_from(root, rel, out, cap);
}

void lang_load(const char *root, void (*log)(const char *line)) {
    char dir[PATH_CAP], file[PATH_CAP], opt[PATH_CAP], rel[2 * PATH_CAP + 16], path[PATH_CAP];
    const char *used = "";
    uint64_t t0 = thread_now_us(), t1;
    int ok = 0;
    folder_key(root, "LanguagesDir", "Support\\Languages", dir, sizeof(dir));
    rfm_config_value(root, "LanguagesFile", "GAME.DIC", file, sizeof(file));
    if (g_test_file[0]) {
        /* The test word's file stands for LanguagesDir + LanguagesFile (lang_test_words). */
        dir[0] = 0;
        str_copy(file, sizeof(file), g_test_file);
    }
    clear_table();
    /* LanguagesDir + LanguagesFile, then GAME.DIC of that folder, then GAME.DIC of OptionsDir (spec_langue 1.1). */
    snprintf(rel, sizeof(rel), "%s%s", dir, file);
    if (game_file(root, rel, path, sizeof(path))) ok = load_path(path, log);
    if (!ok) {
        snprintf(rel, sizeof(rel), "%sGAME.DIC", dir);
        if (game_file(root, rel, path, sizeof(path))) ok = load_path(path, log);
    }
    if (!ok) {
        folder_key(root, "OptionsDir", "UIData\\", opt, sizeof(opt));
        snprintf(rel, sizeof(rel), "%sGAME.DIC", opt);
        if (game_file(root, rel, path, sizeof(path))) ok = load_path(path, log);
    }
    if (ok) used = rel;
    else clear_table();
    /* The file's name gives the language of ~Rain Tyre Name (common.c lang_compound). */
    lang_set_file(ok ? path : "");
    lang_set_lookup(lookup);
    t1 = thread_now_us();
    if (log) {
        char line[5 * PATH_CAP + 256];
        double per = 0.0;
        /* The cost of one lookup: every key found once and as many missed (the HUD's texts are mostly found). */
        if (g_count > 0) {
            uint64_t b0 = thread_now_us(), b1;
            long keep = g_lookups;
            int i;
            for (i = 0; i < g_count; i++) {
                (void)lookup(g_entry[i].key);
                (void)lookup(g_entry[i].text);
            }
            b1 = thread_now_us();
            g_lookups = keep;
            per = (double)(b1 - b0) / (2.0 * (double)g_count);
        }
        snprintf(line, sizeof(line),
                 "lang: %s%s (LanguagesDir \"%s\", LanguagesFile \"%s\"): %d entries, %u bytes of text, %u bytes of table, "
                 "read in %.2f ms, %.3f us per lookup%s%s",
                 ok ? "" : "no dictionary, English", ok ? used : "", dir, file, g_count, (unsigned)g_arena_size,
                 (unsigned)((size_t)g_count * sizeof(LangEntry)), (double)(t1 - t0) / 1000.0, per, g_locale[0] ? ", locale " : "",
                 g_locale);
        log(line);
    }
}

void lang_test_words(const char *autotest_text, const char *root, void (*log)(const char *line)) {
    const char *t = autotest_text ? strstr(autotest_text, "langdic=") : 0;
    size_t n;
    if (!t) return;
    n = strcspn(t + 8, " \t\r\n");
    if (n >= sizeof(g_test_file)) n = sizeof(g_test_file) - 1;
    memcpy(g_test_file, t + 8, n);
    g_test_file[n] = 0;
    lang_load(root, log);
}

const char *lang_locale(void) {
    return g_locale;
}

int lang_locale_american(void) {
    return strcasecmp(lang_tr("__OSC_LOCALE_STRING"), "American") == 0;
}

void lang_upper(char *text) {
    static const unsigned char k_1252[128] = {
        0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
        0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x8A, 0x9B, 0x8C, 0x9D, 0x8E, 0x9F,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
        0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xF7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0x9F,
    };
    static const unsigned char k_1250[128] = {
        0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
        0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x8A, 0x9B, 0x8C, 0x8D, 0x8E, 0x8F,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
        0xB0, 0xB1, 0xB2, 0xA3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xA5, 0xAA, 0xBB, 0xBC, 0xBD, 0xBC, 0xAF,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xF7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xFF,
    };
    unsigned char *p;
    for (p = (unsigned char *)text; p && *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = (unsigned char)(*p - 32);
        else if (*p >= 128 && g_locale_cp == 1252) *p = k_1252[*p - 128];
        else if (*p >= 128 && g_locale_cp == 1250) *p = k_1250[*p - 128];
    }
}

/* ---- the code page 850 of the game's fonts and keyboard tables ---- */

static const unsigned short k_cp850[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00F8, 0x00A3, 0x00D8, 0x00D7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x00AE, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1, 0x00C2, 0x00C0, 0x00A9, 0x2563, 0x2551, 0x2557, 0x255D, 0x00A2, 0x00A5, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x00E3, 0x00C3, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4,
    0x00F0, 0x00D0, 0x00CA, 0x00CB, 0x00C8, 0x0131, 0x00CD, 0x00CE, 0x00CF, 0x2518, 0x250C, 0x2588, 0x2584, 0x00A6, 0x00CC, 0x2580,
    0x00D3, 0x00DF, 0x00D4, 0x00D2, 0x00F5, 0x00D5, 0x00B5, 0x00FE, 0x00DE, 0x00DA, 0x00DB, 0x00D9, 0x00FD, 0x00DD, 0x00AF, 0x00B4,
    0x00AD, 0x00B1, 0x2017, 0x00BE, 0x00B6, 0x00A7, 0x00F7, 0x00B8, 0x00B0, 0x00A8, 0x00B7, 0x00B9, 0x00B3, 0x00B2, 0x25A0, 0x00A0,
};

int cp850_from_unicode(unsigned u) {
    int i;
    if (u < 128) return (int)u;
    for (i = 0; i < 128; i++) {
        if (k_cp850[i] == u) return 128 + i;
    }
    return 0;
}

unsigned cp850_to_unicode(unsigned char c) {
    return c < 128 ? c : k_cp850[c - 128];
}

int cp850_from_cp1252(unsigned char c) {
    static const unsigned short k_1252_80[32] = {
        0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
        0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
    };
    if (c < 128) return c;
    if (c < 160) return k_1252_80[c - 128] ? cp850_from_unicode(k_1252_80[c - 128]) : 0;
    return cp850_from_unicode(c);
}
