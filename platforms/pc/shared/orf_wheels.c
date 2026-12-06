/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The wheels pack's reader and its rule of recognition (orf_wheels.h; packs/wheels/README.md). */
#include "orf_wheels.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ieq(const char *a, const char *b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

int orf_has_word(const char *name, const char *w) {
    size_t n = strlen(w);
    const char *p;
    if (!n) return 0;
    for (p = name; *p; p++) {
        size_t i;
        for (i = 0; i < n && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)w[i]); i++) {
        }
        if (i == n) {
            /* a whole word: neither a letter nor a digit around it */
            int before = p > name && isalnum((unsigned char)p[-1]), after = isalnum((unsigned char)p[n]);
            if (!before && !after) return 1;
        }
    }
    return 0;
}

/* Every word of list (spaces between them) in name; any (any 1) or all (any 0). An empty list: all 1, any 0. */
static int words_in(const char *name, const char *list, int any) {
    char w[64];
    const char *p = list;
    while (*p) {
        size_t n = 0;
        while (*p == ' ') p++;
        while (p[n] && p[n] != ' ') n++;
        if (!n) break;
        if (n < sizeof(w)) {
            memcpy(w, p, n);
            w[n] = 0;
            if (orf_has_word(name, w)) {
                if (any) return 1;
            } else if (!any) {
                return 0;
            }
        }
        p += n;
    }
    return any ? 0 : 1;
}

static void put(char *dst, size_t cap, const char *s) {
    snprintf(dst, cap, "%s", s);
}

static double num(const char *v) {
    if (ieq(v, "unlimited")) return -1;
    return atof(v);
}

static void set_key(OrfWheelModel *m, const char *k, const char *v) {
    if (ieq(k, "Maker")) put(m->maker, sizeof(m->maker), v);
    else if (ieq(k, "Words")) put(m->words, sizeof(m->words), v);
    else if (ieq(k, "Not")) put(m->not_words, sizeof(m->not_words), v);
    else if (ieq(k, "Software")) put(m->software, sizeof(m->software), v);
    else if (ieq(k, "PeakTorque")) m->peak = num(v);
    else if (ieq(k, "PeakTorqueAlt")) m->peak_alt = num(v);
    else if (ieq(k, "HoldingTorque")) m->holding = num(v);
    else if (ieq(k, "RotationMax")) m->rot_max = num(v);
    else if (ieq(k, "RotationMin")) m->rot_min = num(v);
    else if (ieq(k, "RotationDefault")) m->rot_default = num(v);
    else if (ieq(k, "Drive")) {
        m->drive = ieq(v, "gear") ? ORF_DRIVE_GEAR : ieq(v, "belt") ? ORF_DRIVE_BELT : ieq(v, "hybrid") ? ORF_DRIVE_HYBRID : ieq(v, "direct") ? ORF_DRIVE_DIRECT
                                                                                                                                                  : ORF_DRIVE_UNKNOWN;
    } else if (ieq(k, "Usb")) {
        /* VVVV:PPPP, hexadecimal, spaces between them */
        const char *p = v;
        while (*p && m->nusb < ORF_WHEEL_USB_MAX) {
            char *e;
            unsigned long a, b;
            while (*p == ' ' || *p == ',') p++;
            if (!*p) break;
            a = strtoul(p, &e, 16);
            if (*e != ':') break;
            b = strtoul(e + 1, &e, 16);
            m->usb[m->nusb][0] = (unsigned)a;
            m->usb[m->nusb][1] = (unsigned)b;
            m->nusb++;
            p = e;
        }
    } else if (ieq(k, "Traits")) {
        if (words_in(v, "sine_only", 1)) m->traits |= ORF_TRAIT_SINE_ONLY;
    }
}

int orf_wheels_parse(OrfWheelTable *t, const char *text, const char *file) {
    const char *p = text;
    OrfWheelModel *cur = 0;
    int added = 0;
    if (!text) return 0;
    while (*p) {
        char line[512];
        size_t n = 0, i;
        char *s, *e;
        while (p[n] && p[n] != '\n') n++;
        i = n < sizeof(line) - 1 ? n : sizeof(line) - 1;
        memcpy(line, p, i);
        line[i] = 0;
        p += n;
        if (*p == '\n') p++;
        s = line;
        while (*s == ' ' || *s == '\t' || *s == '\r' || (unsigned char)*s == 0xEF || (unsigned char)*s == 0xBB || (unsigned char)*s == 0xBF) s++;
        e = s + strlen(s);
        while (e > s && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        if (!*s || *s == ';' || *s == '#') continue;
        if (*s == '[') {
            char *c = strchr(s, ']');
            if (!c) continue;
            *c = 0;
            if (t->n == t->cap) {
                int cap = t->cap ? 2 * t->cap : 64;
                OrfWheelModel *m = realloc(t->m, (size_t)cap * sizeof(*m));
                if (!m) return added;
                t->m = m, t->cap = cap;
            }
            cur = &t->m[t->n++];
            memset(cur, 0, sizeof(*cur));
            put(cur->name, sizeof(cur->name), s + 1);
            put(cur->file, sizeof(cur->file), file ? file : "");
            added++;
            continue;
        }
        if (cur) {
            char *eq = strchr(s, '=');
            char *k, *v, *ke;
            if (!eq) continue;
            *eq = 0;
            k = s, v = eq + 1;
            ke = eq;
            while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) *--ke = 0;
            while (*v == ' ' || *v == '\t') v++;
            set_key(cur, k, v);
        }
    }
    return added;
}

void orf_wheels_free(OrfWheelTable *t) {
    free(t->m);
    memset(t, 0, sizeof(*t));
}

static int usb_listed(const OrfWheelModel *m, unsigned vendor, unsigned product) {
    int i;
    for (i = 0; i < m->nusb; i++)
        if (m->usb[i][0] == vendor && m->usb[i][1] == product) return 1;
    return 0;
}

const OrfWheelModel *orf_wheels_match(const OrfWheelTable *t, const char *name, unsigned vendor, unsigned product, int *how) {
    const OrfWheelModel *best = 0;
    int bh = 0, i;
    if (!name) name = "";
    for (i = 0; t && i < t->n; i++) {
        const OrfWheelModel *m = &t->m[i];
        int named = m->words[0] && words_in(name, m->words, 0) && !(m->not_words[0] && words_in(name, m->not_words, 1)), h = 0;
        if (usb_listed(m, vendor, product)) {
            if (m->words[0]) h = named ? 3 : 0;
            else h = 2;
        } else if (named) {
            h = 1;
        }
        /* the first of the best: the pack's order within a file */
        if (h > bh) bh = h, best = m;
    }
    if (how) *how = bh;
    return best;
}

const char *orf_drive_text(int drive) {
    switch (drive) {
    case ORF_DRIVE_GEAR: return "gear";
    case ORF_DRIVE_BELT: return "belt";
    case ORF_DRIVE_HYBRID: return "hybrid (belt and gears)";
    case ORF_DRIVE_DIRECT: return "direct drive";
    }
    return "";
}

int orf_wheel_software_found(const OrfWheelModel *m, const char *installed) {
    char alt[96];
    const char *p;
    if (!m || !m->software[0]) return -1;
    p = m->software;
    while (*p) {
        size_t n = 0;
        while (p[n] && p[n] != '|') n++;
        if (n && n < sizeof(alt)) {
            const char *line = installed ? installed : "";
            memcpy(alt, p, n);
            alt[n] = 0;
            /* each installed program's name: every word of the alternative in it */
            while (*line) {
                char nm[256];
                size_t k = 0;
                while (line[k] && line[k] != '\n') k++;
                if (k < sizeof(nm)) {
                    memcpy(nm, line, k);
                    nm[k] = 0;
                    if (words_in(nm, alt, 0)) return 1;
                }
                line += k;
                if (*line == '\n') line++;
            }
        }
        p += n;
        if (*p == '|') p++;
    }
    return 0;
}

void orf_wheel_describe(const OrfWheelModel *m, char *out, unsigned cap) {
    char a[64] = "", b[64] = "", c[48] = "";
    if (!m) {
        snprintf(out, cap, "not recognised");
        return;
    }
    if (m->peak > 0 && m->peak_alt > 0) snprintf(a, sizeof(a), ", its maker's peak %g or %g N m", m->peak, m->peak_alt);
    else if (m->peak > 0) snprintf(a, sizeof(a), ", its maker's peak %g N m", m->peak);
    if (m->rot_max < 0) snprintf(b, sizeof(b), ", rotation without a limit");
    else if (m->rot_max > 0) snprintf(b, sizeof(b), ", rotation up to %g degrees", m->rot_max);
    if (m->traits & ORF_TRAIT_SINE_ONLY) snprintf(c, sizeof(c), ", periodic effects as sines");
    snprintf(out, cap, "%s (%s%s%s%s; packs/wheels %s)", m->name, m->drive ? orf_drive_text(m->drive) : "drive not known", a, b, c, m->file);
}
