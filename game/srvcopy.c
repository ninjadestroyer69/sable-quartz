/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The servers' copies cleaned (srvcopy.h; docs/MULTIPLAYER.md, "The servers' copies cleaned"). */
#include "srvcopy.h"

#include "common.h"
#include "modfs.h"
#include "netarc.h"
#include "netdl.h"
#include "plat.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The session's copies (srvcopy_session): never deleted while it lasts. */
static char g_use[MODFS_SESSION_MAX][MODFS_SESSION_PATH];
static int g_use_n;

static void say(SrvCopyLog log, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(SrvCopyLog log, const char *fmt, ...) {
    char line[900];
    va_list ap;
    if (!log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    log(line);
}

static double mib(uint64_t b) {
    return (double)b / 1048576.0;
}

/* "Servers/<16 hex>/<name>": its key and its name (1), 0 another path. */
static int rel_split(const char *rel, char key[17], char *name, size_t cap) {
    size_t s = strlen(MODFS_SERVERS);
    const char *k = rel + s + 1, *n;
    if (strncmp(rel, MODFS_SERVERS, s) != 0 || rel[s] != '/' || strlen(k) < 18 || k[16] != '/') return 0;
    memcpy(key, k, 16);
    key[16] = 0;
    n = k + 17;
    if (!srvnote_key_ok(key) || strchr(n, '/') || !srvnote_name_ok(n) || strlen(n) >= cap) return 0;
    str_copy(name, cap, n);
    return 1;
}

static void dir_of(const char *root, const char *key, char *out, size_t cap) {
    snprintf(out, cap, "%s/Mods/%s/%s", root, MODFS_SERVERS, key);
}

static void file_of(const char *root, const char *key, const char *name, char *out, size_t cap) {
    snprintf(out, cap, "%s/Mods/%s/%s/%s", root, MODFS_SERVERS, key, name);
}

/* The folder's note: 1 valid (out), 0 none, -1 one that is not valid (too long, not a note, another folder's). */
static int note_load(const char *root, const char *key, SrvNote *out) {
    char path[PATH_CAP], text[SRVNOTE_MAX + 1];
    int fd, n;
    file_of(root, key, SRVNOTE_FILE, path, sizeof(path));
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    n = plat_read(fd, text, sizeof(text));
    plat_close(fd);
    if (n <= 0 || n > SRVNOTE_MAX || !srvnote_read(text, (size_t)n, out) || strcmp(out->key, key) != 0) return -1;
    return 1;
}

/* The note written beside its archive (a temporary file renamed: a note is whole or not there). 1 written. */
static int note_save(const char *root, const SrvNote *nt) {
    char path[PATH_CAP], tmp[PATH_CAP], text[SRVNOTE_MAX + 1];
    size_t len = srvnote_write(nt, text, sizeof(text));
    int fd, ok;
    if (!len) return 0;
    file_of(root, nt->key, SRVNOTE_FILE, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    fd = plat_open(tmp, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (fd < 0) return 0;
    ok = plat_write(fd, text, len) == (int)len;
    plat_close(fd);
    if (ok) {
        plat_remove(path);
        ok = plat_rename(tmp, path) == 0;
    }
    if (!ok) plat_remove(tmp);
    return ok;
}

/* Seconds since 1970 of a file's date as the file system gives it (0 unknown). */
static long long file_seconds(const PlatTime *t) {
    long long s = srvnote_seconds(t->year, t->month, t->day, t->hour, t->minute, t->second);
    return s > 0 ? s : 0;
}

static long long now_s(void) {
    long long t = plat_unix_time();
    return t > 0 ? t : 0;
}

/* A copy without a note (from before the notes): adopted when its path and its recomputed fingerprint are a copy's
   (srvcopy.h), its note written with last_read (-1: its file's date). 1 adopted (out), 0 not a copy's. */
static int adopt(const char *root, const char *key, const char *name, const char *server, long long last_read, SrvNote *out, SrvCopyLog log) {
    char path[PATH_CAP], hex[17];
    PlatStat st;
    uint64_t size;
    uint8_t cd[32];
    memset(out, 0, sizeof(*out));
    file_of(root, key, name, path, sizeof(path));
    if (!srvnote_key_ok(key) || !srvnote_name_ok(name) || plat_stat(path, &st) != 0 || st.is_dir || !netarc_cd_sha(path, &size, cd)) return 0;
    srvnote_hex8(cd, hex);
    if (strcmp(hex, key) == 0) out->kind = SRVNOTE_ARCHIVE;
    else if (srvnote_item_name(name)) out->kind = SRVNOTE_FILES;
    else return 0;
    str_copy(out->key, sizeof(out->key), key);
    str_copy(out->name, sizeof(out->name), name);
    out->size = size;
    memcpy(out->cdsha, cd, 32);
    str_copy(out->server, sizeof(out->server), server ? server : "");
    out->downloaded = file_seconds(&st.mtime);
    if (!out->downloaded) out->downloaded = now_s();
    out->last_read = last_read >= 0 ? last_read : out->downloaded;
    if (!note_save(root, out)) {
        say(log, "srvcopy: %s/%s/%s: a copy from before the notes, its note could not be written", MODFS_SERVERS, key, name);
        return 0;
    }
    {
        char d[32];
        srvnote_date(out->last_read, d, sizeof(d));
        say(log, "srvcopy: %s/%s/%s (%.1f MiB): a copy from before the notes (%s), adopted: its note written, last read %s%s", MODFS_SERVERS, key,
            name, mib(size), out->kind == SRVNOTE_ARCHIVE ? "its folder named by its directory's SHA-256" : "an item's files' copy",
            d, last_read >= 0 ? " (read now)" : " (its file's date)");
    }
    return 1;
}

void srvcopy_made(const char *root, const char *rel, const char *server, SrvCopyLog log) {
    char key[17], name[SRVNOTE_NAME], path[PATH_CAP], hex[17];
    uint64_t size;
    uint8_t cd[32];
    SrvNote nt;
    if (!root || !rel || !rel_split(rel, key, name, sizeof(name))) return;
    file_of(root, key, name, path, sizeof(path));
    if (!netarc_cd_sha(path, &size, cd)) {
        say(log, "srvcopy: Mods/%s: its directory cannot be read: no note (never cleaned)", rel);
        return;
    }
    memset(&nt, 0, sizeof(nt));
    srvnote_hex8(cd, hex);
    nt.kind = strcmp(hex, key) == 0 ? SRVNOTE_ARCHIVE : SRVNOTE_FILES;
    str_copy(nt.key, sizeof(nt.key), key);
    str_copy(nt.name, sizeof(nt.name), name);
    nt.size = size;
    memcpy(nt.cdsha, cd, 32);
    /* (the server's name as a line: a control character becomes '?') */
    {
        size_t i;
        str_copy(nt.server, sizeof(nt.server), server ? server : "");
        for (i = 0; nt.server[i]; i++)
            if ((unsigned char)nt.server[i] < 0x20 || nt.server[i] == 0x7f) nt.server[i] = '?';
    }
    nt.downloaded = nt.last_read = now_s();
    if (note_save(root, &nt)) say(log, "srvcopy: Mods/%s (%.1f MiB) from %s: its note written (%s)", rel, mib(size), nt.server[0] ? nt.server : "a server",
                                  SRVNOTE_FILE);
    else say(log, "srvcopy: Mods/%s: its note could not be written (never cleaned)", rel);
}

void srvcopy_session(const char *root, const char *const *rels, int n, const char *server, SrvCopyLog log) {
    int k;
    long long now = now_s();
    g_use_n = 0;
    if (!root) return;
    for (k = 0; k < n; k++) {
        char key[17], name[SRVNOTE_NAME];
        SrvNote nt;
        int r;
        if (!rels[k] || !rel_split(rels[k], key, name, sizeof(name))) continue;
        if (g_use_n < MODFS_SESSION_MAX) str_copy(g_use[g_use_n++], sizeof(g_use[0]), rels[k]);
        r = note_load(root, key, &nt);
        if (r == 0) {
            adopt(root, key, name, server, now, &nt, log);
            continue;
        }
        if (r < 0 || strcmp(nt.name, name) != 0) {
            say(log, "srvcopy: Mods/%s: its folder's note is not its own: left as it is", rels[k]);
            continue;
        }
        nt.last_read = now;
        if (server && server[0] && !nt.server[0]) {
            size_t i;
            str_copy(nt.server, sizeof(nt.server), server);
            for (i = 0; nt.server[i]; i++)
                if ((unsigned char)nt.server[i] < 0x20 || nt.server[i] == 0x7f) nt.server[i] = '?';
        }
        if (!note_save(root, &nt)) say(log, "srvcopy: Mods/%s: its last read could not be noted", rels[k]);
        else say(log, "srvcopy: Mods/%s: read by this session, its note's last read now", rels[k]);
    }
}

/* ---- the cleaning ---- */

typedef struct Copy {
    SrvNote nt;
    int use;      /* the session's (never deleted) */
    int gone;     /* deleted */
} Copy;

static int in_use(const char *key, const char *name) {
    char rel[MODFS_SESSION_PATH];
    int k;
    snprintf(rel, sizeof(rel), "%s/%s/%s", MODFS_SERVERS, key, name);
    for (k = 0; k < g_use_n; k++)
        if (strcmp(g_use[k], rel) == 0) return 1;
    return 0;
}

/* A copy deleted, its archive first checked again against its note; its folder removed once empty. 1 deleted. */
static int copy_delete(const char *root, Copy *c, const char *why, SrvCopyLog log) {
    char path[PATH_CAP], dir[PATH_CAP], d[32];
    uint64_t size;
    uint8_t cd[32];
    long long now = now_s(), days;
    file_of(root, c->nt.key, c->nt.name, path, sizeof(path));
    if (!netarc_cd_sha(path, &size, cd) || size != c->nt.size || memcmp(cd, c->nt.cdsha, 32) != 0) {
        say(log, "srvcopy: %s/%s/%s: not deleted: the archive there is not the one its note names (its size or its directory's SHA-256)",
            MODFS_SERVERS, c->nt.key, c->nt.name);
        return 0;
    }
    if (plat_remove(path) != 0) {
        say(log, "srvcopy: %s/%s/%s: could not be deleted (in use?)", MODFS_SERVERS, c->nt.key, c->nt.name);
        return 0;
    }
    file_of(root, c->nt.key, SRVNOTE_FILE, path, sizeof(path));
    plat_remove(path);
    file_of(root, c->nt.key, SRVNOTE_FILE ".tmp", path, sizeof(path));
    plat_remove(path);
    dir_of(root, c->nt.key, dir, sizeof(dir));
    srvnote_date(c->nt.last_read, d, sizeof(d));
    days = now > c->nt.last_read ? (now - c->nt.last_read + 43200) / 86400 : 0;
    say(log, "srvcopy: %s/%s/%s deleted (%.1f MiB, from %s, last read %s, %lld day%s ago): %s%s", MODFS_SERVERS, c->nt.key, c->nt.name,
        mib(c->nt.size), c->nt.server[0] ? c->nt.server : "a server not noted", d, days, days == 1 ? "" : "s",
        why, plat_rmdir(dir) == 0 ? "" : " (its folder kept: other files in it)");
    c->gone = 1;
    return 1;
}

static int by_last_read(const void *a, const void *b) {
    const Copy *x = *(const Copy *const *)a, *y = *(const Copy *const *)b;
    if (x->nt.last_read != y->nt.last_read) return x->nt.last_read < y->nt.last_read ? -1 : 1;
    return strcmp(x->nt.key, y->nt.key);
}

int srvcopy_clean(const char *root, double days, double max_gib, SrvCopyLog log) {
    char dir[PATH_CAP], why[200];
    PlatDirEntry ent;
    Copy *c = 0;
    Copy **order = 0;
    int d, n = 0, cap = 0, k, adopted = 0, left = 0, notes_gone = 0, del[3] = {0, 0, 0}, in_session = 0;
    uint64_t total = 0, bytes_del[3] = {0, 0, 0}, kept = 0;
    long long now = now_s();
    int st = netdl_client_state();
    if (!root || !root[0]) return 0;
    /* where downloads go only: an Open-rFactor copy, the Vita's folder (never the player's own installation) */
    if (strcmp(plat_own_root(root), root) != 0) return 0;
    snprintf(dir, sizeof(dir), "%s/Mods/%s", root, MODFS_SERVERS);
    d = plat_dir_open(dir);
    if (d < 0) return 0;
    if (st == NETDL_WAIT || st == NETDL_ASK || st == NETDL_GET) {
        plat_dir_close(d);
        say(log, "srvcopy: Mods/%s not cleaned now: a join's download is under way", MODFS_SERVERS);
        return -1;
    }
    while (plat_dir_read(d, &ent) > 0) {
        SrvNote nt;
        int r;
        if (!strcmp(ent.name, ".") || !strcmp(ent.name, "..")) continue;
        if (!ent.st.is_dir || !srvnote_key_ok(ent.name)) {
            left++;
            say(log, "srvcopy: %s/%s: not one of the port's copies (%s): left as it is", MODFS_SERVERS, ent.name,
                ent.st.is_dir ? "a folder not named by 16 hex digits" : "a file outside a copy's folder");
            continue;
        }
        r = note_load(root, ent.name, &nt);
        if (r < 0) {
            left++;
            say(log, "srvcopy: %s/%s: its note is not one the port reads: left as it is", MODFS_SERVERS, ent.name);
            continue;
        }
        if (r == 0) {
            /* a copy from before the notes: its one archive of a copy's name and fingerprint */
            char sub[PATH_CAP], found[SRVNOTE_NAME] = "";
            PlatDirEntry e2;
            int d2, zips = 0;
            dir_of(root, ent.name, sub, sizeof(sub));
            d2 = plat_dir_open(sub);
            if (d2 >= 0) {
                while (plat_dir_read(d2, &e2) > 0) {
                    if (e2.st.is_dir || !srvnote_name_ok(e2.name)) continue;
                    if (!zips++) str_copy(found, sizeof(found), e2.name);
                }
                plat_dir_close(d2);
            }
            if (zips != 1 || !adopt(root, ent.name, found, "", -1, &nt, log)) {
                left++;
                say(log, "srvcopy: %s/%s: no note, and %s: left as it is", MODFS_SERVERS, ent.name,
                    zips == 0 ? "no archive in it" : zips > 1 ? "more than one archive in it" : "its archive is not a copy's (its name, its fingerprint)");
                continue;
            }
            adopted++;
        }
        {
            char path[PATH_CAP];
            PlatStat fs;
            file_of(root, nt.key, nt.name, path, sizeof(path));
            if (plat_stat(path, &fs) != 0) {
                /* its archive deleted by hand: the note alone is removed, then the folder once empty */
                char sub[PATH_CAP];
                file_of(root, nt.key, SRVNOTE_FILE, path, sizeof(path));
                plat_remove(path);
                dir_of(root, nt.key, sub, sizeof(sub));
                plat_rmdir(sub);
                notes_gone++;
                say(log, "srvcopy: %s/%s: its archive %s is gone: its note removed", MODFS_SERVERS, nt.key, nt.name);
                continue;
            }
            if (fs.is_dir || fs.size != nt.size) {
                left++;
                say(log, "srvcopy: %s/%s/%s: its size is not its note's: left as it is", MODFS_SERVERS, nt.key, nt.name);
                continue;
            }
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            c = xrealloc(c, sizeof(Copy) * (size_t)cap);
        }
        memset(&c[n], 0, sizeof(Copy));
        c[n].nt = nt;
        c[n].use = in_use(nt.key, nt.name);
        in_session += c[n].use;
        total += nt.size;
        n++;
    }
    plat_dir_close(d);
    /* (a) the player now has the same archive as Mods/<its name> */
    for (k = 0; k < n; k++) {
        char path[PATH_CAP];
        PlatStat fs;
        uint64_t size;
        uint8_t cd[32];
        if (c[k].use) continue;
        snprintf(path, sizeof(path), "%s/Mods/%s", root, c[k].nt.name);
        if (plat_stat(path, &fs) != 0 || fs.is_dir || fs.size != c[k].nt.size || !netarc_cd_sha(path, &size, cd) || size != c[k].nt.size ||
            memcmp(cd, c[k].nt.cdsha, 32) != 0)
            continue;
        snprintf(why, sizeof(why), "the same archive is now Mods/%s (its size and its directory's SHA-256): this copy is no longer read", c[k].nt.name);
        if (copy_delete(root, &c[k], why, log)) del[0]++, bytes_del[0] += c[k].nt.size, total -= c[k].nt.size;
    }
    /* (b) no session read it for ~MP Server Copies Days */
    if (days > 0 && now > 0) {
        for (k = 0; k < n; k++) {
            if (c[k].use || c[k].gone || (double)(now - c[k].nt.last_read) <= days * 86400.0) continue;
            snprintf(why, sizeof(why), "no session read it for more than %g days (~MP Server Copies Days)", days);
            if (copy_delete(root, &c[k], why, log)) del[1]++, bytes_del[1] += c[k].nt.size, total -= c[k].nt.size;
        }
    }
    /* (c) more than ~MP Server Copies Max: the least recently read first */
    if (max_gib > 0 && (double)total > max_gib * 1073741824.0) {
        int m = 0;
        order = xmalloc(sizeof(Copy *) * (size_t)(n ? n : 1));
        for (k = 0; k < n; k++)
            if (!c[k].use && !c[k].gone) order[m++] = &c[k];
        qsort(order, (size_t)m, sizeof(Copy *), by_last_read);
        for (k = 0; k < m && (double)total > max_gib * 1073741824.0; k++) {
            snprintf(why, sizeof(why), "the copies took %.1f MiB, more than %g GiB (~MP Server Copies Max): the least recently read first", mib(total),
                     max_gib);
            if (copy_delete(root, order[k], why, log)) del[2]++, bytes_del[2] += order[k]->nt.size, total -= order[k]->nt.size;
        }
        free(order);
    }
    for (k = 0; k < n; k++)
        if (!c[k].gone) kept += c[k].nt.size;
    if (n || left || notes_gone)
        say(log,
            "srvcopy: Mods/%s: %d copies (%d adopted, %d of the session), %d deleted (%.1f MiB: %d the same as the player's, %d by their age, %d by the "
            "size), %d kept (%.1f MiB); %d other items left as they are%s",
            MODFS_SERVERS, n, adopted, in_session, del[0] + del[1] + del[2], mib(bytes_del[0] + bytes_del[1] + bytes_del[2]), del[0], del[1], del[2],
            n - del[0] - del[1] - del[2], mib(kept), left, notes_gone ? "; notes of archives gone removed" : "");
    free(c);
    return del[0] + del[1] + del[2];
}
