/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A menu theme's own small store (themestore.h). No file access here: theme_api.c reads and writes the file (write_file:
   beside it, then in its place), this module only reads and writes its bytes. */
#include "themestore.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char k_head[] = "OpenRFactorThemeData 1\n";

int themestore_key_ok(const char *key) {
    size_t i;
    if (!key || !key[0]) return 0;
    for (i = 0; key[i]; i++) {
        char c = key[i];
        if (i >= THEMESTORE_KEY) return 0;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

int themestore_utf8_ok(const char *str, size_t n) {
    const unsigned char *s = (const unsigned char *)str;
    size_t i = 0;
    while (i < n) {
        unsigned c = s[i];
        size_t k, len;
        unsigned cp;
        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF) len = 2, cp = c & 0x1Fu;
        else if (c >= 0xE0 && c <= 0xEF) len = 3, cp = c & 0x0Fu;
        else if (c >= 0xF0 && c <= 0xF4) len = 4, cp = c & 0x07u;
        else return 0;
        if (n - i < len) return 0;
        for (k = 1; k < len; k++) {
            if ((s[i + k] & 0xC0u) != 0x80u) return 0;
            cp = (cp << 6) | (s[i + k] & 0x3Fu);
        }
        if ((len == 3 && cp < 0x800u) || (len == 4 && cp < 0x10000u) || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return 0;
        i += len;
    }
    return 1;
}

static int find(const ThemeStore *s, const char *key) {
    int i;
    for (i = 0; i < s->n; i++) {
        if (strcmp(s->e[i].key, key) == 0) return i;
    }
    return -1;
}

int themestore_set(ThemeStore *s, const char *key, const char *text, size_t len) {
    int i;
    char *copy = 0;
    size_t old;
    if (!themestore_key_ok(key) || (len && !text) || !themestore_utf8_ok(text, len)) return 0;
    i = find(s, key);
    old = i >= 0 ? s->e[i].len : 0;
    if (len > THEMESTORE_BYTES || s->bytes - old + len > THEMESTORE_BYTES) return 0;
    if (len == 0) {
        /* an empty text: the key taken out */
        if (i >= 0) {
            free(s->e[i].text);
            s->bytes -= old;
            s->e[i] = s->e[s->n - 1];
            s->n--;
        }
        return 1;
    }
    if (i < 0 && s->n >= THEMESTORE_KEYS) return 0;
    copy = (char *)malloc(len + 1);
    if (!copy) return 0;
    memcpy(copy, text, len);
    copy[len] = 0;
    if (i < 0) {
        i = s->n++;
        memset(&s->e[i], 0, sizeof(s->e[i]));
        memcpy(s->e[i].key, key, strlen(key) + 1);
    } else {
        free(s->e[i].text);
    }
    s->e[i].text = copy;
    s->e[i].len = len;
    s->bytes = s->bytes - old + len;
    return 1;
}

const char *themestore_get(const ThemeStore *s, const char *key, size_t *len) {
    int i = themestore_key_ok(key) ? find(s, key) : -1;
    if (i < 0) return 0;
    if (len) *len = s->e[i].len;
    return s->e[i].text;
}

int themestore_parse(ThemeStore *s, const uint8_t *data, size_t n) {
    size_t p = sizeof(k_head) - 1;
    if (!data || n < p || memcmp(data, k_head, p) != 0) return n == 0;
    while (p < n) {
        char key[THEMESTORE_KEY + 1];
        size_t k = 0, len = 0, digits = 0;
        /* "<key> <bytes>\n" */
        while (p < n && data[p] != ' ' && k < THEMESTORE_KEY) key[k++] = (char)data[p++];
        key[k] = 0;
        if (p >= n || data[p] != ' ' || !themestore_key_ok(key)) return 0;
        p++;
        while (p < n && data[p] >= '0' && data[p] <= '9' && digits < 6) len = len * 10 + (size_t)(data[p++] - '0'), digits++;
        if (!digits || p >= n || data[p] != '\n' || len == 0 || len > THEMESTORE_BYTES) return 0;
        p++;
        /* the text's bytes, then a line feed */
        if (n - p < len + 1 || data[p + len] != '\n') return 0;
        if (find(s, key) >= 0 || !themestore_set(s, key, (const char *)data + p, len)) return 0;
        p += len + 1;
    }
    return 1;
}

uint8_t *themestore_write(const ThemeStore *s, size_t *n) {
    size_t cap = sizeof(k_head) + s->bytes + (size_t)s->n * (THEMESTORE_KEY + 16), p;
    uint8_t *out = (uint8_t *)malloc(cap);
    int i;
    *n = 0;
    if (!out) return 0;
    memcpy(out, k_head, sizeof(k_head) - 1);
    p = sizeof(k_head) - 1;
    for (i = 0; i < s->n; i++) {
        p += (size_t)snprintf((char *)out + p, cap - p, "%s %u\n", s->e[i].key, (unsigned)s->e[i].len);
        memcpy(out + p, s->e[i].text, s->e[i].len);
        p += s->e[i].len;
        out[p++] = '\n';
    }
    *n = p;
    return out;
}

void themestore_free(ThemeStore *s) {
    int i;
    for (i = 0; i < s->n; i++) free(s->e[i].text);
    s->n = 0;
    s->bytes = 0;
}
