/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The note of a server's copy (srvnote.h; docs/MULTIPLAYER.md, "The servers' copies cleaned"). */
#include "srvnote.h"

#include <stdio.h>
#include <string.h>

#define SRVNOTE_HEAD "[Server copy]"

int srvnote_key_ok(const char *s) {
    int i;
    for (i = 0; i < 16; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
    return s[16] == 0;
}

int srvnote_name_ok(const char *name) {
    size_t len = strlen(name), i;
    const char *ext;
    if (len < 5 || len >= SRVNOTE_NAME || name[0] == '.' || name[0] == ' ') return 0;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c > 0x7e || strchr("/\\:*?\"<>|", c)) return 0;
    }
    ext = name + len - 4;
    return ext[0] == '.' && (ext[1] | 0x20) == 'z' && (ext[2] | 0x20) == 'i' && (ext[3] | 0x20) == 'p';
}

int srvnote_item_name(const char *name) {
    static const char tail[] = " (downloaded).zip";
    size_t len = strlen(name), t = sizeof(tail) - 1, i;
    if (len <= t || strcmp(name + len - t, tail) != 0) return 0;
    for (i = 0; i < len - t; i++) {
        char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

/* Days since 1970-01-01 of a civil date (the proleptic Gregorian calendar, eras of 400 years). */
static long long days_of(int y, int m, int d) {
    long long era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

long long srvnote_seconds(int year, int month, int day, int hour, int minute, int second) {
    static const int mdays[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (year < 1970 || year > 9999 || month < 1 || month > 12 || day < 1 || day > mdays[month - 1] || (month == 2 && day == 29 && !leap) ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59)
        return -1;
    return days_of(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
}

void srvnote_date(long long t, char *out, size_t cap) {
    long long z, era, doe, yoe, y, doy, mp, d, m, s;
    if (t < 0) t = 0;
    z = t / 86400 + 719468;
    s = t % 86400;
    era = z / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    snprintf(out, cap, "%04lld-%02lld-%02lld %02lld:%02lld:%02lld UTC", y, m, d, s / 3600, s / 60 % 60, s % 60);
}

void srvnote_hex8(const uint8_t sha[32], char out[17]) {
    static const char hex[] = "0123456789abcdef";
    int k;
    for (k = 0; k < 8; k++) {
        out[2 * k] = hex[sha[k] >> 4];
        out[2 * k + 1] = hex[sha[k] & 15];
    }
    out[16] = 0;
}

static int server_ok(const char *s) {
    size_t i, n = strlen(s);
    if (n >= SRVNOTE_SERVER) return 0;
    for (i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    return 1;
}

/* A date's limits: 1970 to the end of 9999. */
static int date_ok(long long t) {
    return t >= 0 && t <= srvnote_seconds(9999, 12, 31, 23, 59, 59);
}

int srvnote_valid(const SrvNote *n) {
    char hex[17];
    if ((n->kind != SRVNOTE_ARCHIVE && n->kind != SRVNOTE_FILES) || !srvnote_key_ok(n->key) || !srvnote_name_ok(n->name) || !server_ok(n->server) ||
        !date_ok(n->downloaded) || !date_ok(n->last_read) || n->size > (uint64_t)1 << 62)
        return 0;
    /* an archive's folder is named by its fingerprint */
    srvnote_hex8(n->cdsha, hex);
    return n->kind != SRVNOTE_ARCHIVE || strcmp(hex, n->key) == 0;
}

size_t srvnote_write(const SrvNote *n, char *out, size_t cap) {
    static const char hex[] = "0123456789abcdef";
    char sha[65], dl[32], lr[32];
    int k, w;
    if (!cap) return 0;
    out[0] = 0;
    if (!srvnote_valid(n)) return 0;
    for (k = 0; k < 32; k++) {
        sha[2 * k] = hex[n->cdsha[k] >> 4];
        sha[2 * k + 1] = hex[n->cdsha[k] & 15];
    }
    sha[64] = 0;
    srvnote_date(n->downloaded, dl, sizeof(dl));
    srvnote_date(n->last_read, lr, sizeof(lr));
    w = snprintf(out, cap,
                 "; Open-rFactor: a server's archive kept apart for that server's sessions (docs/MULTIPLAYER.md, \"Same name, other content\").\n"
                 "; The game deletes it when it is no longer needed (~MP Server Copies Days, ~MP Server Copies Max), the launcher's Empty too;\n"
                 "; it is downloaded again at the next session on that server.\n" SRVNOTE_HEAD "\n"
                 "Version=1\nKind=%s\nKey=%s\nArchive=%s\nSize=%llu\nDirectory SHA-256=%s\nServer=%s\nDownloaded=%s\nLast read=%s\n",
                 n->kind == SRVNOTE_ARCHIVE ? "archive" : "files", n->key, n->name, (unsigned long long)n->size, sha, n->server, dl, lr);
    if (w <= 0 || (size_t)w >= cap || (size_t)w > SRVNOTE_MAX) {
        out[0] = 0;
        return 0;
    }
    return (size_t)w;
}

static int hexval(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* "YYYY-MM-DD hh:mm:ss UTC" exactly. */
static long long read_date(const char *v) {
    int f[6], k, at = 0;
    static const int width[6] = {4, 2, 2, 2, 2, 2};
    static const char sep[6] = {'-', '-', ' ', ':', ':', ' '};
    for (k = 0; k < 6; k++) {
        int i, x = 0;
        for (i = 0; i < width[k]; i++, at++) {
            if (v[at] < '0' || v[at] > '9') return -1;
            x = x * 10 + (v[at] - '0');
        }
        if (v[at++] != sep[k]) return -1;
        f[k] = x;
    }
    if (strcmp(v + at, "UTC") != 0) return -1;
    return srvnote_seconds(f[0], f[1], f[2], f[3], f[4], f[5]);
}

int srvnote_read(const char *text, size_t len, SrvNote *out) {
    enum { G_VERSION = 1, G_KIND = 2, G_KEY = 4, G_NAME = 8, G_SIZE = 16, G_SHA = 32, G_SERVER = 64, G_DL = 128, G_LR = 256, G_ALL = 511 };
    size_t at = 0;
    int got = 0, head = 0;
    memset(out, 0, sizeof(*out));
    if (len > SRVNOTE_MAX) len = SRVNOTE_MAX;
    while (at < len) {
        char line[SRVNOTE_SERVER + 64], *eq, *v;
        size_t e = at, n;
        while (e < len && text[e] != '\n' && text[e]) e++;
        n = e - at;
        if (n && text[at + n - 1] == '\r') n--;
        if (e < len && !text[e]) len = e; /* a zero ends the text */
        if (!n || text[at] == ';') {
            at = e + 1;
            continue;
        }
        if (n >= sizeof(line)) goto bad;
        memcpy(line, text + at, n);
        line[n] = 0;
        at = e + 1;
        if (!head) {
            if (strcmp(line, SRVNOTE_HEAD) != 0) goto bad;
            head = 1;
            continue;
        }
        eq = strchr(line, '=');
        if (!eq) goto bad;
        *eq = 0;
        v = eq + 1;
        if (!strcmp(line, "Version")) {
            if (strcmp(v, "1") != 0) goto bad;
            got |= G_VERSION;
        } else if (!strcmp(line, "Kind")) {
            if (!strcmp(v, "archive")) out->kind = SRVNOTE_ARCHIVE;
            else if (!strcmp(v, "files")) out->kind = SRVNOTE_FILES;
            else goto bad;
            got |= G_KIND;
        } else if (!strcmp(line, "Key")) {
            if (!srvnote_key_ok(v)) goto bad;
            memcpy(out->key, v, 17);
            got |= G_KEY;
        } else if (!strcmp(line, "Archive")) {
            if (!srvnote_name_ok(v)) goto bad;
            memcpy(out->name, v, strlen(v) + 1);
            got |= G_NAME;
        } else if (!strcmp(line, "Size")) {
            uint64_t x = 0;
            const char *p = v;
            if (!*p || strlen(p) > 19) goto bad;
            for (; *p; p++) {
                if (*p < '0' || *p > '9') goto bad;
                x = x * 10 + (uint64_t)(*p - '0');
            }
            out->size = x;
            got |= G_SIZE;
        } else if (!strcmp(line, "Directory SHA-256")) {
            int k;
            if (strlen(v) != 64) goto bad;
            for (k = 0; k < 32; k++) {
                int hi = hexval(v[2 * k]), lo = hexval(v[2 * k + 1]);
                if (hi < 0 || lo < 0) goto bad;
                out->cdsha[k] = (uint8_t)(hi << 4 | lo);
            }
            got |= G_SHA;
        } else if (!strcmp(line, "Server")) {
            if (!server_ok(v)) goto bad;
            memcpy(out->server, v, strlen(v) + 1);
            got |= G_SERVER;
        } else if (!strcmp(line, "Downloaded") || !strcmp(line, "Last read")) {
            long long t = read_date(v);
            if (t < 0) goto bad;
            if (line[0] == 'D') out->downloaded = t, got |= G_DL;
            else out->last_read = t, got |= G_LR;
        }
        /* (a key of a later version's is passed over) */
    }
    if (got != G_ALL || !srvnote_valid(out)) goto bad;
    return 1;
bad:
    memset(out, 0, sizeof(*out));
    return 0;
}
