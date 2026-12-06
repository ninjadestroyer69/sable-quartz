/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netsvm.h"

#include "nethash.h"

#include <stdio.h>
#include <string.h>

/* The reader of a setup file from the network (netsvm.h). No allocation: the caller gives the output. */

static void why_set(char *why, size_t wcap, const char *text, int line) {
    if (!why || !wcap) return;
    if (line > 0) snprintf(why, wcap, "line %d: %s", line, text);
    else snprintf(why, wcap, "%s", text);
}

static int lower(int c) {
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int eq_ci(const char *a, int na, const char *b) {
    int i;
    if (na != (int)strlen(b)) return 0;
    for (i = 0; i < na; i++) {
        if (lower((unsigned char)a[i]) != lower((unsigned char)b[i])) return 0;
    }
    return 1;
}

static int is_digit(int c) {
    return c >= '0' && c <= '9';
}

static int is_alnum(int c) {
    return is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/* An optional "//text" after a value (the game's display text), else nothing; spaces before it allowed. */
static int tail_ok(const char *p, const char *e) {
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    return p == e || (e - p >= 2 && p[0] == '/' && p[1] == '/');
}

/* An integer of at most 6 digits, with a sign. */
static const char *int_end(const char *p, const char *e) {
    const char *d;
    if (p < e && (*p == '-' || *p == '+')) p++;
    d = p;
    while (p < e && is_digit((unsigned char)*p) && p - d < 7) p++;
    return p > d && p - d <= 6 ? p : 0;
}

/* A quoted text without a quote inside, of at most max bytes; returns the end after the closing quote. */
static const char *quoted_end(const char *p, const char *e, int max) {
    const char *s;
    if (p >= e || *p != '"') return 0;
    s = ++p;
    while (p < e && *p != '"') p++;
    if (p >= e || p - s > max) return 0;
    return p + 1;
}

/* A decimal of the sliders (the game writes %f): a sign, digits, a point and digits. */
static const char *dec_end(const char *p, const char *e) {
    const char *d;
    if (p < e && (*p == '-' || *p == '+')) p++;
    d = p;
    while (p < e && is_digit((unsigned char)*p) && p - d < 12) p++;
    if (p < e && *p == '.') {
        const char *f = ++p;
        while (p < e && is_digit((unsigned char)*p) && p - f < 12) p++;
    }
    return p > d && p - d <= 25 ? p : 0;
}

static const char *const k_sections[] = {"GENERAL",  "LEFTFENDER", "RIGHTFENDER", "FRONTWING",  "REARWING",
                                         "BODYAERO", "SUSPENSION", "CONTROLS",    "ENGINE",     "DRIVELINE",
                                         "FRONTLEFT", "FRONTRIGHT", "REARLEFT",   "REARRIGHT",  "BASIC"};

/* One line, trimmed (s..e): 0 refused, 1 kept, 2 a key line kept. */
static int line_ok(const char *s, const char *e, const char **fault) {
    const char *eq, *k, *ke, *v;
    size_t i;
    if (s == e) return 1;
    if (e - s >= 2 && s[0] == '/' && s[1] == '/') return 1;
    if (*s == '[') {
        if (e[-1] != ']') return *fault = "a section not closed", 0;
        for (i = 0; i < sizeof(k_sections) / sizeof(k_sections[0]); i++) {
            if (eq_ci(s + 1, (int)(e - s - 2), k_sections[i])) return 1;
        }
        return *fault = "a section the game's setup files do not have", 0;
    }
    for (eq = s; eq < e && *eq != '='; eq++) {
    }
    if (eq >= e) return *fault = "neither a key, a section nor a comment", 0;
    k = s;
    ke = eq;
    while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
    if (ke == k || ke - k > 48) return *fault = "a key's name empty or too long", 0;
    for (v = k; v < ke; v++) {
        if (!is_alnum((unsigned char)*v)) return *fault = "a key's name with a character other than a letter or a digit", 0;
    }
    v = eq + 1;
    while (v < e && (*v == ' ' || *v == '\t')) v++;
    if (eq_ci(k, (int)(ke - k), "VehicleClassSetting")) {
        const char *q = quoted_end(v, e, 160);
        return q && tail_ok(q, e) ? 2 : (*fault = "VehicleClassSetting not a quoted class", 0);
    }
    if (eq_ci(k, (int)(ke - k), "UpgradeSetting")) {
        const char *q = v;
        if (q < e && *q == '(') q = int_end(q + 1, e);
        else q = 0;
        if (q && q < e && *q == ',') q = int_end(q + 1, e);
        else q = 0;
        if (q && q < e && *q == ')') q++;
        else q = 0;
        return q && tail_ok(q, e) ? 2 : (*fault = "UpgradeSetting not (a,b)", 0);
    }
    if (ke - k > 7 && eq_ci(ke - 7, 7, "Setting")) {
        const char *q = int_end(v, e);
        return q && tail_ok(q, e) ? 2 : (*fault = "a setting's notch not an integer", 0);
    }
    if (eq_ci(k, (int)(ke - k), "Notes")) {
        const char *q = quoted_end(v, e, 128);
        return q && tail_ok(q, e) ? 2 : (*fault = "Notes not a quoted text of 128 bytes at most", 0);
    }
    if (eq_ci(k, (int)(ke - k), "Symmetric") || eq_ci(k, (int)(ke - k), "Custom")) {
        return v < e && (*v == '0' || *v == '1') && tail_ok(v + 1, e) ? 2 : (*fault = "a flag other than 0 or 1", 0);
    }
    if (eq_ci(k, (int)(ke - k), "Downforce") || eq_ci(k, (int)(ke - k), "Balance") || eq_ci(k, (int)(ke - k), "Ride") ||
        eq_ci(k, (int)(ke - k), "Gearing")) {
        const char *q = dec_end(v, e);
        return q && tail_ok(q, e) ? 2 : (*fault = "a slider not a decimal", 0);
    }
    return *fault = "a key the game's setup reader does not take", 0;
}

int netsvm_check(const char *in, int n, char *out, int cap, int blank_notes, char *why, size_t wcap) {
    int at = 0, o = 0, lines = 0, keys = 0;
    why_set(why, wcap, "", 0);
    if (!in || !out || n <= 0 || n > NET_SVM_MAX || cap < n + 2) {
        why_set(why, wcap, "empty or larger than a setup file", 0);
        return 0;
    }
    while (at < n) {
        int s = at, e, r, k;
        const char *fault = "";
        while (at < n && in[at] != '\n') at++;
        e = at;
        if (at < n) at++;
        if (e > s && in[e - 1] == '\r') e--;
        if (++lines > NETSVM_LINES) {
            why_set(why, wcap, "more lines than a setup file has", 0);
            return 0;
        }
        if (e - s > NETSVM_LINE) {
            why_set(why, wcap, "a line too long", lines);
            return 0;
        }
        for (k = s; k < e; k++) {
            unsigned char c = (unsigned char)in[k];
            if ((c < 32 && c != '\t') || c == 127) {
                why_set(why, wcap, "a control character", lines);
                return 0;
            }
        }
        while (s < e && (in[s] == ' ' || in[s] == '\t')) s++;
        while (e > s && (in[e - 1] == ' ' || in[e - 1] == '\t')) e--;
        if (blank_notes && e - s >= 6 && eq_ci(in + s, 5, "Notes")) {
            /* Notes="..." (the key, spaces, then "="): its value is not sent. */
            int q = s + 5;
            while (q < e && (in[q] == ' ' || in[q] == '\t')) q++;
            if (q < e && in[q] == '=') {
                static const char blank[] = "Notes=\"\"";
                if (o + (int)sizeof(blank) > cap - 1) {
                    why_set(why, wcap, "no room", 0);
                    return 0;
                }
                memcpy(out + o, blank, sizeof(blank) - 1);
                o += (int)sizeof(blank) - 1;
                out[o++] = '\n';
                keys++;
                continue;
            }
        }
        r = line_ok(in + s, in + e, &fault);
        if (!r) {
            why_set(why, wcap, fault, lines);
            return 0;
        }
        keys += r == 2;
        if (o + (e - s) + 1 > cap - 1) {
            why_set(why, wcap, "no room", 0);
            return 0;
        }
        memcpy(out + o, in + s, (size_t)(e - s));
        o += e - s;
        out[o++] = '\n';
    }
    out[o] = 0;
    if (!keys) {
        why_set(why, wcap, "no setting in it", 0);
        return 0;
    }
    return o;
}

void netsvm_file_base(const char *name, char *out, size_t cap) {
    static const char *const reserved[] = {"CON", "PRN", "AUX", "NUL"};
    size_t o = 0, i;
    const char *p = name ? name : "";
    char base[48];
    if (!out || !cap) return;
    while (*p == ' ') p++;
    for (; *p && o < 40; p++) {
        unsigned char c = (unsigned char)*p;
        base[o++] = c < 32 || c > 126 || strchr("<>:\"/\\|?*", c) ? '_' : (char)c;
    }
    while (o > 0 && (base[o - 1] == '.' || base[o - 1] == ' ')) o--;
    base[o] = 0;
    if (!o) {
        snprintf(out, cap, "Unknown");
        return;
    }
    {
        /* A reserved name of Windows, with or without an extension. */
        size_t stem = strcspn(base, ".");
        int bad = 0;
        for (i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++) bad |= eq_ci(base, (int)stem, reserved[i]);
        if (stem == 4 && (eq_ci(base, 3, "COM") || eq_ci(base, 3, "LPT")) && base[3] >= '1' && base[3] <= '9') bad = 1;
        snprintf(out, cap, "%s%s", bad ? "_" : "", base);
    }
}

int netsvm_rx_add(NetSvmRx *rx, const NetSvm *m) {
    int at;
    if (!rx || !m) return -1;
    if (m->part == 0) {
        rx->on = 1;
        rx->what = m->what;
        rx->from = m->from;
        rx->to = m->to;
        rx->serial = m->serial;
        rx->next = 0;
        rx->total = m->total;
        rx->got = 0;
        memcpy(rx->sha, m->sha, 32);
    } else if (!rx->on || m->serial != rx->serial || m->what != rx->what || m->from != rx->from || m->to != rx->to ||
               m->total != rx->total || m->part != rx->next || memcmp(m->sha, rx->sha, 32) != 0) {
        rx->on = 0;
        return -1;
    }
    at = m->part * NET_SVM_PART;
    if (at != rx->got || at + m->len > rx->total || rx->total > NET_SVM_MAX) {
        rx->on = 0;
        return -1;
    }
    memcpy(rx->text + at, m->data, m->len);
    rx->got += m->len;
    rx->next++;
    if (rx->got < rx->total) return 0;
    rx->text[rx->total] = 0;
    rx->on = 0;
    {
        uint8_t sha[32];
        net_sha256(rx->text, (size_t)rx->total, sha);
        if (memcmp(sha, rx->sha, 32) != 0) return -2;
    }
    return 1;
}
