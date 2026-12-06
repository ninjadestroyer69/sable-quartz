/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "profile.h"

#include "common.h"
#include "fsutil.h"
#include "plat.h"

#include <math.h>
#include <strings.h>

/* ---- a player file as lines ---- */

typedef struct PlrText {
    char **lines;
    int count, cap;
    int crlf;      /* the file's lines end with CR LF */
    int final_eol; /* the last line has its line end */
    int dirty;
    char path[PATH_CAP];
    char name[64];
} PlrText;

static PlrText g_plr;

static void text_free(PlrText *t) {
    int i;
    for (i = 0; i < t->count; i++) free(t->lines[i]);
    free(t->lines);
    memset(t, 0, sizeof(*t));
}

static void text_insert(PlrText *t, int at, const char *line) {
    if (t->count == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 128;
        t->lines = xrealloc(t->lines, (size_t)t->cap * sizeof(char *));
    }
    if (at < 0 || at > t->count) at = t->count;
    memmove(&t->lines[at + 1], &t->lines[at], (size_t)(t->count - at) * sizeof(char *));
    t->lines[at] = xstrdup(line);
    t->count++;
}

static void text_parse(PlrText *t, const char *data, size_t size) {
    size_t i = 0;
    t->crlf = 0;
    t->final_eol = size > 0 && data[size - 1] == '\n';
    while (i < size) {
        size_t start = i, end;
        char *line;
        while (i < size && data[i] != '\n') i++;
        end = i;
        if (end > start && data[end - 1] == '\r') {
            end--;
            t->crlf = 1;
        }
        line = xmalloc(end - start + 1);
        memcpy(line, data + start, end - start);
        line[end - start] = 0;
        text_insert(t, t->count, line);
        free(line);
        if (i < size) i++;
    }
}

static int text_write(const PlrText *t, const char *path) {
    size_t total = 16, n = 0;
    char *out;
    int i, ok;
    for (i = 0; i < t->count; i++) total += strlen(t->lines[i]) + 2;
    out = xmalloc(total);
    for (i = 0; i < t->count; i++) {
        size_t len = strlen(t->lines[i]);
        memcpy(out + n, t->lines[i], len);
        n += len;
        if (i + 1 < t->count || t->final_eol) {
            if (t->crlf) out[n++] = '\r';
            out[n++] = '\n';
        }
    }
    ok = write_file(path, out, n);
    free(out);
    return ok;
}

/* The key of a "Key=value // comment" line; 0 for comments, sections and other lines. */
static int line_key(const char *line, char *key, size_t cap) {
    const char *p = line, *eq;
    size_t n;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p || *p == '[' || (p[0] == '/' && p[1] == '/')) return 0;
    eq = strchr(p, '=');
    if (!eq) return 0;
    n = (size_t)(eq - p);
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
    if (n == 0 || n >= cap) return 0;
    memcpy(key, p, n);
    key[n] = 0;
    return 1;
}

/* The section name of a "[ DRIVER ]" line, 0 otherwise. */
static int line_section(const char *line, char *out, size_t cap) {
    const char *p = line, *end;
    size_t n;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '[') return 0;
    p++;
    end = strchr(p, ']');
    if (!end) return 0;
    while (*p == ' ') p++;
    n = (size_t)(end - p);
    while (n > 0 && p[n - 1] == ' ') n--;
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
    return 1;
}

static int text_find(const PlrText *t, const char *key) {
    char k[96];
    int i;
    for (i = 0; i < t->count; i++) {
        if (line_key(t->lines[i], k, sizeof(k)) && strcasecmp(k, key) == 0) return i;
    }
    return -1;
}

/* Where the value of a key line sits: inside its quotes, else up to the comment, blanks left out. */
static void value_span(const char *line, size_t *start, size_t *end, int *quoted) {
    const char *eq = strchr(line, '=');
    const char *p = eq ? eq + 1 : line + strlen(line);
    const char *q;
    while (*p == ' ' || *p == '\t') p++;
    *quoted = *p == '"';
    if (*quoted) {
        p++;
        q = strchr(p, '"');
        if (!q) q = p + strlen(p);
    } else {
        q = strstr(p, "//");
        if (!q) q = p + strlen(p);
        while (q > p && (q[-1] == ' ' || q[-1] == '\t')) q--;
    }
    *start = (size_t)(p - line);
    *end = (size_t)(q - line);
}

static int text_get(const PlrText *t, const char *key, char *out, size_t cap) {
    int i = text_find(t, key);
    size_t a, b, n;
    int quoted;
    if (cap) out[0] = 0;
    if (i < 0) return 0;
    value_span(t->lines[i], &a, &b, &quoted);
    n = b - a;
    if (n >= cap) n = cap - 1;
    memcpy(out, t->lines[i] + a, n);
    out[n] = 0;
    return 1;
}

/* The line after which a new key of that section goes: its last key line (or its header); -1 without the section. */
static int section_end(const PlrText *t, const char *section) {
    char name[64], k[96];
    int i, at = -1;
    for (i = 0; i < t->count; i++) {
        if (line_section(t->lines[i], name, sizeof(name))) {
            if (at >= 0) break;
            if (strcasecmp(name, section) == 0) at = i;
        } else if (at >= 0 && line_key(t->lines[i], k, sizeof(k))) {
            at = i;
        }
    }
    return at;
}

static int last_filled(const PlrText *t) {
    int i;
    for (i = t->count - 1; i >= 0; i--) {
        const char *p = t->lines[i];
        while (*p == ' ' || *p == '\t') p++;
        if (*p) return i;
    }
    return -1;
}

static int text_set(PlrText *t, const char *section, const char *key, const char *value) {
    int i = text_find(t, key);
    char *line;
    size_t a, b, len;
    int quoted;
    if (i >= 0) {
        const char *old = t->lines[i];
        value_span(old, &a, &b, &quoted);
        if (b - a == strlen(value) && strncmp(old + a, value, b - a) == 0) return 0;
        len = strlen(old) - (b - a) + strlen(value) + 1;
        line = xmalloc(len);
        memcpy(line, old, a);
        memcpy(line + a, value, strlen(value));
        strcpy(line + a + strlen(value), old + b);
        free(t->lines[i]);
        t->lines[i] = line;
        t->dirty = 1;
        return 1;
    }
    len = strlen(key) + strlen(value) + 8;
    line = xmalloc(len);
    snprintf(line, len, "%s=\"%s\"", key, value);
    i = section && section[0] ? section_end(t, section) : -1;
    if (i < 0 && section && section[0]) {
        char head[80];
        int last = last_filled(t);
        if (last >= 0) text_insert(t, last + 1, "");
        snprintf(head, sizeof(head), "[ %s ]", section);
        text_insert(t, last + 2, head);
        i = last + 2;
    } else if (i < 0) {
        i = last_filled(t);
    }
    text_insert(t, i + 1, line);
    free(line);
    t->dirty = 1;
    return 1;
}

static void format_number(const PlrText *t, const char *key, float value, char *out, size_t cap) {
    char old[64];
    if (value == 0.0f) value = 0.0f; /* no "-0.00000" */
    if (t && text_get(t, key, old, sizeof(old)) && old[0] && !strpbrk(old, "eE")) {
        const char *dot = strchr(old, '.');
        if (dot) {
            int dec = (int)strspn(dot + 1, "0123456789");
            snprintf(out, cap, "%.*f", dec, value);
        } else {
            snprintf(out, cap, "%ld", lrintf(value));
        }
        return;
    }
    if (fabsf(value) < 1.0e9f && value == floorf(value)) snprintf(out, cap, "%ld", lrintf(value));
    else snprintf(out, cap, "%.5f", value);
}

/* ---- the profiles on the card ---- */

#define PROFILES 64

static struct {
    char name[64];
    char path[PATH_CAP];
} g_list[PROFILES];
static int g_count;
static char g_header[96];
static int g_header_read;

static int has_ext(const char *name, const char *ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n > e && strcasecmp(name + n - e, ext) == 0;
}

static void scan_dir(const char *dir, const char *folder, int depth) {
    int fd;
    PlatDirEntry ent;
    if (depth > 6) return;
    fd = plat_dir_open(dir);
    if (fd < 0) return;
    memset(&ent, 0, sizeof(ent));
    while (plat_dir_read(fd, &ent) > 0) {
        char path[PATH_CAP];
        if (ent.name[0] == '.' || strlen(dir) + strlen(ent.name) + 2 > sizeof(path)) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, ent.name);
        if (ent.st.is_dir) {
            scan_dir(path, ent.name, depth + 1);
        } else if (has_ext(ent.name, ".plr") && g_count < PROFILES) {
            char stem[64];
            str_copy(stem, sizeof(stem), ent.name);
            stem[strlen(stem) - 4] = 0;
            /* The dedicated servers' own files are not players. */
            if (!profile_is_server(stem, folder)) {
                str_copy(g_list[g_count].name, sizeof(g_list[0].name), stem);
                str_copy(g_list[g_count].path, sizeof(g_list[0].path), path);
                g_count++;
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    plat_dir_close(fd);
}

static int cmp_profile(const void *a, const void *b) {
    return strcasecmp(((const char *)a), ((const char *)b));
}

int profile_scan(const char *root) {
    char dir[PATH_CAP];
    g_count = 0;
    snprintf(dir, sizeof(dir), "%s/UserData", plat_own_root(root));
    scan_dir(dir, 0, 0);
    qsort(g_list, (size_t)g_count, sizeof(g_list[0]), cmp_profile);
    return g_count;
}

int profile_count(void) {
    return g_count;
}

const char *profile_name(int index) {
    return index >= 0 && index < g_count ? g_list[index].name : "";
}

const char *profile_path(int index) {
    return index >= 0 && index < g_count ? g_list[index].path : "";
}

int profile_find(const char *name) {
    int i;
    for (i = 0; name && i < g_count; i++) {
        if (strcasecmp(g_list[i].name, name) == 0) return i;
    }
    return -1;
}

const char *profile_header_line(const char *root) {
    if (!g_header_read) {
        char path[PATH_CAP];
        uint8_t *data = 0;
        size_t size = 0, n = 0;
        g_header_read = 1;
        g_header[0] = 0;
        if (root && find_ci(root, "Config.ini", path, sizeof(path)) && read_file(path, &data, &size)) {
            while (n < size && data[n] != '\r' && data[n] != '\n' && n + 1 < sizeof(g_header)) n++;
            if (n >= 2 && data[0] == '/' && data[1] == '/') {
                memcpy(g_header, data, n);
                g_header[n] = 0;
            }
            free(data);
        }
    }
    /* Without Config.ini on the card: the same line heads the player file the engine wrote. */
    if (!g_header[0] && g_plr.count > 0 && strncmp(g_plr.lines[0], "//[[", 4) == 0) return g_plr.lines[0];
    return g_header;
}

/* ---- the current profile ---- */

int profile_is_server(const char *stem, const char *folder) {
    const char *d;
    if (!stem || !folder || strcasecmp(stem, folder) != 0 || strncasecmp(stem, "DedicatedServer", 15) != 0) return 0;
    for (d = stem + 15; *d; d++) {
        if (*d < '0' || *d > '9') return 0;
    }
    return 1;
}

int profile_open(const char *root, const char *name) {
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    int i = profile_find(name);
    text_free(&g_plr);
    if (!name || !name[0]) return 0;
    if (i >= 0) {
        str_copy(path, sizeof(path), g_list[i].path);
    } else {
        char dir[PATH_CAP], file[96];
        snprintf(dir, sizeof(dir), "%s/UserData/%s", plat_own_root(root), name);
        snprintf(file, sizeof(file), "%s.plr", name);
        if (!find_ci(dir, file, path, sizeof(path))) return 0;
    }
    if (!read_file(path, &data, &size)) return 0;
    text_parse(&g_plr, (const char *)data, size);
    free(data);
    str_copy(g_plr.path, sizeof(g_plr.path), path);
    str_copy(g_plr.name, sizeof(g_plr.name), i >= 0 ? g_list[i].name : name);
    return 1;
}

const char *profile_current(void) {
    return g_plr.name;
}

const char *profile_current_path(void) {
    return g_plr.name[0] ? g_plr.path : "";
}

int profile_has_key(const char *key) {
    return g_plr.name[0] && text_find(&g_plr, key) >= 0;
}

int profile_get(const char *key, char *out, size_t cap) {
    return g_plr.name[0] ? text_get(&g_plr, key, out, cap) : (cap ? (out[0] = 0) : 0);
}

int profile_set_text(const char *section, const char *key, const char *value) {
    if (!g_plr.name[0]) return 0;
    return text_set(&g_plr, section, key, value ? value : "");
}

void profile_format_number(const char *key, float value, char *out, size_t cap) {
    format_number(g_plr.name[0] ? &g_plr : 0, key, value, out, cap);
}

int profile_set_number(const char *section, const char *key, float value) {
    char text[48];
    if (!g_plr.name[0]) return 0;
    format_number(&g_plr, key, value, text, sizeof(text));
    return text_set(&g_plr, section, key, text);
}

static void (*g_save_hook)(void);

void profile_set_save_hook(void (*fn)(void)) {
    g_save_hook = fn;
}

int profile_save(void) {
    if (!g_plr.name[0] || !g_plr.dirty) return 1;
    if (!text_write(&g_plr, g_plr.path)) return 0;
    g_plr.dirty = 0;
    if (g_save_hook) g_save_hook();
    return 1;
}

/* ---- creating and deleting ---- */

int profile_create(const char *root, const char *name, const char *birth, const char *location, const char *game) {
    PlrText t;
    char dir[PATH_CAP], path[PATH_CAP], id[16];
    int i, ok;
    if (!name || !name[0]) return PROFILE_FAILED;
    profile_scan(root);
    if (profile_find(name) >= 0) return PROFILE_EXISTS;
    memset(&t, 0, sizeof(t));
    if (g_plr.name[0]) {
        /* The player object in use, written under the new name. */
        for (i = 0; i < g_plr.count; i++) text_insert(&t, t.count, g_plr.lines[i]);
        t.crlf = g_plr.crlf;
        t.final_eol = g_plr.final_eol;
    } else {
        /* First start: the two sections the profile pages fill; the game's defaults for every other key. */
        static const char *const scene[] = {"Scene File", "Scene Description", "AI Database File"};
        static const char *const driver[] = {"Vehicle File", "Team", "Original Driver", "Nationality", "Birth Date", "Location",
                                             "Game Description", "Season", "Helmet"};
        const char *head = profile_header_line(root);
        t.crlf = 1;
        t.final_eol = 1;
        if (head[0]) {
            text_insert(&t, t.count, head);
            text_insert(&t, t.count, "");
        }
        text_insert(&t, t.count, "[ SCENE ]");
        for (i = 0; i < 3; i++) text_set(&t, "SCENE", scene[i], "");
        text_insert(&t, t.count, "");
        text_insert(&t, t.count, "[ DRIVER ]");
        for (i = 0; i < 9; i++) text_set(&t, "DRIVER", driver[i], "");
    }
    text_set(&t, "DRIVER", "Birth Date", birth ? birth : "");
    text_set(&t, "DRIVER", "Location", location ? location : "");
    text_set(&t, "DRIVER", "Season", "");
    if (game && game[0]) text_set(&t, "DRIVER", "Game Description", game);
    /* A new identity for multiplayer (port's draw: the game's generator is not established). */
    snprintf(id, sizeof(id), "%d", (int)((uint32_t)thread_now_us() % 65536u) - 32768);
    text_set(&t, "DRIVER", "Unique ID", id);
    snprintf(dir, sizeof(dir), "%s/UserData/%s", plat_own_root(root), name);
    make_dirs(dir);
    snprintf(path, sizeof(path), "%s/%s.PLR", dir, name);
    ok = text_write(&t, path);
    text_free(&t);
    profile_scan(root);
    return ok ? PROFILE_CREATED : PROFILE_FAILED;
}

/* Everything under dir, then dir. */
static void remove_tree(const char *dir, int depth) {
    int fd;
    PlatDirEntry ent;
    if (depth > 8) return;
    fd = plat_dir_open(dir);
    if (fd >= 0) {
        memset(&ent, 0, sizeof(ent));
        while (plat_dir_read(fd, &ent) > 0) {
            char path[PATH_CAP];
            if (ent.name[0] != '.' && strlen(dir) + strlen(ent.name) + 2 <= sizeof(path)) {
                snprintf(path, sizeof(path), "%s/%s", dir, ent.name);
                if (ent.st.is_dir) remove_tree(path, depth + 1);
                else plat_remove(path);
            }
            memset(&ent, 0, sizeof(ent));
        }
        plat_dir_close(fd);
    }
    plat_rmdir(dir);
}

int profile_delete(const char *root, const char *name) {
    char dir[PATH_CAP], base[96], users[PATH_CAP];
    const char *slash;
    int i;
    profile_scan(root);
    i = profile_find(name);
    if (i < 0) return 0;
    parent_of(g_list[i].path, dir, sizeof(dir));
    slash = strrchr(dir, '/');
    str_copy(base, sizeof(base), slash ? slash + 1 : dir);
    snprintf(users, sizeof(users), "%s/UserData/", plat_own_root(root));
    if (strcasecmp(g_plr.name, g_list[i].name) == 0) text_free(&g_plr);
    if (strcasecmp(base, g_list[i].name) == 0 && strncasecmp(dir, users, strlen(users)) == 0 && strlen(dir) > strlen(users)) {
        remove_tree(dir, 0);
    } else {
        plat_remove(g_list[i].path);
    }
    profile_scan(root);
    return 1;
}
