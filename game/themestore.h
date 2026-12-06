/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* A menu theme's own small store (sys.save and sys.load, theme_api.c; docs/MODDING_THEMES.md): texts under simple keys,
   kept in a file of the port's own folder (themes_data/<theme's folder>.txt), never in the game's folder nor in the
   theme's. Keys: 1 to 32 of A-Z a-z 0-9 _ -; texts: valid UTF-8, 64 KiB in all at most, 256 keys at most.

   The file: a first line "OpenRFactorThemeData 1", then for each key a line "<key> <bytes>", the text's bytes and a line
   feed. Its reading is bounded by the file's size and the limits above; a fault ends it, the keys read before it kept.
   tools/filefuzz fuzzes it (random and mutated files, each at the end of a page whose next page cannot be read). */

#define THEMESTORE_KEY 32
#define THEMESTORE_KEYS 256
#define THEMESTORE_BYTES 65536

typedef struct ThemeStoreEntry {
    char key[THEMESTORE_KEY + 1];
    char *text;
    size_t len;
} ThemeStoreEntry;

typedef struct ThemeStore {
    ThemeStoreEntry e[THEMESTORE_KEYS];
    int n;
    size_t bytes; /* the texts' bytes in all */
} ThemeStore;

/* 1 for a key of 1 to 32 of A-Z a-z 0-9 _ - (no path, no dot). */
int themestore_key_ok(const char *key);
/* 1 for valid UTF-8 (no overlong form, no surrogate, nothing above U+10FFFF). */
int themestore_utf8_ok(const char *s, size_t n);
/* A file's bytes read into an empty store: 1 whole, 0 a fault (the keys read before it kept). */
int themestore_parse(ThemeStore *s, const uint8_t *data, size_t n);
/* A key set to a text (an empty text takes the key out): 1, or 0 refused (the key, the UTF-8, the limits). */
int themestore_set(ThemeStore *s, const char *key, const char *text, size_t len);
/* A key's text (its length in *len), 0 without it. */
const char *themestore_get(const ThemeStore *s, const char *key, size_t *len);
/* The file's bytes (malloc'd, *n their size), 0 when out of memory. */
uint8_t *themestore_write(const ThemeStore *s, size_t *n);
void themestore_free(ThemeStore *s);
