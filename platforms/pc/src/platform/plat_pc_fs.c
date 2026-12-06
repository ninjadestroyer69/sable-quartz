/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "common.h"
#include "orf_config.h"
#include "pc.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <zlib.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The PC's files and folders (plat.h), in UTF-8 over the system's UTF-16 calls.

   The player's installation is read-only. Two folders take everything the program writes:
   - run/ (RunDir, beside rfpc.exe by default): the port's own folder (log.txt, autotest.txt, cache/) and its own
     root for the profiles (plat_own_root), with its copy of the installation's UserData made at the first start;
   - the same run/ stands over the installation, as a safety net, for any path of plat.h under the game's folder (the
     common code writes under plat_own_root since rfvita 4200676: garage, replays, results; docs/PORTING_PC.md,
     "The PC platform layer (`src/platform`)"): a path under <game>/UserData always means run/UserData (but
     UserData/Controller, whose controller files the installation may get later: is_userdata); any other path under
     <game> is written in run/<same path>, read from there when it exists there and from the installation otherwise, and
     a folder lists both. A file of the installation is never written, moved or removed.
   A copy made by Open-rFactor's installer (its OpenRFactor.install) belongs to Open-rFactor: there the port uses the
   copy's own folders as the game uses its own, from its root (the user's wish, 27 November 2026): plat_own_root is the
   copy's root (UserData, ReplayFridge and the folders its Config.ini names: SaveDir, ReplayDir, LogDir...), with no map
   over it; run/ keeps only the port's own files (log.txt, autotest.txt, cache/). A copy whose run/ holds the profiles
   of a version before (run/UserData, run/ReplayFridge) gets them at its root at the start (pc_copy_takes_run). */

/* ---- UTF-8 <-> UTF-16 ----
   The common code's paths are the game's ANSI bytes (page 1252: a dictionary's text, a name typed in its code page 850,
   a GDB's TrackName): each segment that is not UTF-8 is read in that page first (path_to_system, common.h), and the
   names a folder lists come back in it (name_from_system), as the game's ANSI calls gave them (spec_langue 3.3). */

wchar_t *pc_wide(const char *utf8_in) {
    char sys_path[MAX_PATH * 4];
    const char *utf8 = path_to_system(utf8_in, sys_path, sizeof(sys_path));
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, 0, 0);
    wchar_t *w;
    if (n <= 0) return 0;
    w = malloc((size_t)n * sizeof(wchar_t));
    if (w && MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, n) <= 0) {
        free(w);
        w = 0;
    }
    return w;
}

int pc_utf8(const wchar_t *wide, char *out, size_t cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)cap, 0, 0);
    if (n <= 0) {
        if (cap) out[0] = 0;
        return 0;
    }
    return 1;
}

/* ---- the roots ---- */

static char g_game[MAX_PATH * 3];    /* the installation, '/' and no trailing slash */
static char g_run[MAX_PATH * 3];     /* RunDir as the paths use it (relative to the program's folder by default) */
static char g_run_abs[MAX_PATH * 3]; /* the same, absolute */
static char g_cache[MAX_PATH * 3 + 8];
static int g_copy; /* the game folder is a copy made by Open-rFactor's installer: its own folders, no map over it */

static void slashes(char *s) {
    for (; *s; s++) {
        if (*s == '\\') *s = '/';
    }
}

static void strip_tail(char *s) {
    size_t n = strlen(s);
    while (n > 3 && s[n - 1] == '/') s[--n] = 0;
}

static int full_path(const char *in, char *out, size_t cap) {
    wchar_t *w = pc_wide(in), buf[MAX_PATH * 2];
    DWORD n;
    if (!w) return 0;
    n = GetFullPathNameW(w, (DWORD)(sizeof(buf) / sizeof(buf[0])), buf, 0);
    free(w);
    if (!n || n >= sizeof(buf) / sizeof(buf[0]) || !pc_utf8(buf, out, cap)) return 0;
    slashes(out);
    strip_tail(out);
    return 1;
}

static int has_ui(const char *root) {
    char path[MAX_PATH * 3 + 32];
    wchar_t *w;
    DWORD a;
    snprintf(path, sizeof(path), "%s/UIData/UI.OSC", root);
    w = pc_wide(path);
    a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* The mark of a copy made by the Open-rFactor installer: OpenRFactor.install at the installation's root (its Version,
   Original and State lines, written into text). Such a copy belongs to Open-rFactor: its installer, its launcher and the
   port may write in it (the rain tyres, Config.ini; docs/PORTING_PC.md, "Installer and launcher"). A folder without it
   is the player's own installation, read only. rfpc itself writes only under RunDir in either case. */
static int pc_copy_mark(const char *root, char *text, size_t cap) {
    char path[MAX_PATH * 3 + 32], line[600], version[64] = "", original[MAX_PATH * 3] = "", state[32] = "";
    wchar_t *w;
    FILE *f;
    snprintf(path, sizeof(path), "%s/OpenRFactor.install", root);
    w = pc_wide(path);
    f = w ? _wfopen(w, L"rb") : 0;
    free(w);
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        char *e = line + strlen(line);
        while (e > line && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ')) *--e = 0;
        if (!strncmp(line, "Version=", 8)) snprintf(version, sizeof(version), "%s", line + 8);
        else if (!strncmp(line, "Original=", 9)) snprintf(original, sizeof(original), "%s", line + 9);
        else if (!strncmp(line, "State=", 6)) snprintf(state, sizeof(state), "%s", line + 6);
    }
    fclose(f);
    snprintf(text, cap, "version %s, copied from %s, %s", version[0] ? version : "?", original[0] ? original : "?", state[0] ? state : "?");
    return 1;
}

/* The game's Config.ini when the game folder has none (a game never started: rFactor.exe writes it at its start, before
   it reads it; spec_pc_video 1.9, shared/orf_config.c): in Open-rFactor's copy, written as the game writes it; the
   player's own installation is never written: there the game's defaults are read without the file, as before. */
static void pc_config_ini(int copy) {
    char path[MAX_PATH * 3 + 32], text[4096];
    wchar_t *w;
    FILE *f;
    size_t n;
    int ok;
    snprintf(path, sizeof(path), "%s/Config.ini", g_game);
    w = pc_wide(path);
    if (!w || GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) {
        free(w);
        return;
    }
    if (!copy) {
        pc_log("rfpc: Config.ini: none in %s: the game's defaults (the game writes them at its first start; the installation is read only)", g_game);
        free(w);
        return;
    }
    n = orf_config_default(text, sizeof(text));
    f = _wfopen(w, L"wb");
    ok = f && fwrite(text, 1, n, f) == n;
    if (f && fclose(f)) ok = 0;
    free(w);
    pc_log("rfpc: Config.ini: none in Open-rFactor's copy %s: %s with the game's defaults, as rFactor.exe writes it at its first start", g_game,
           ok ? "written" : "could not be written");
}

void pc_roots_init(void) {
    const char *root = pc_setting("GameRoot", 0), *run = pc_setting("RunDir", "run");
    char mark[MAX_PATH * 3 + 128];
    if (root && root[0]) {
        full_path(root, g_game, sizeof(g_game));
    } else {
        /* rfpc placed inside the installation (or a folder below it): the first folder above rfpc.exe that holds
           UIData/UI.OSC. None: g_game stays empty, and the start says so and ends (pc_start, plat_pc.c). */
        char dir[sizeof(g_game)];
        snprintf(dir, sizeof(dir), "%s", pc_exe_dir());
        for (;;) {
            char *slash;
            if (has_ui(dir)) {
                snprintf(g_game, sizeof(g_game), "%s", dir);
                break;
            }
            slash = strrchr(dir, '/');
            if (!slash || slash == dir) break;
            *slash = 0;
        }
    }
    snprintf(g_run, sizeof(g_run), "%s", run && run[0] ? run : "run");
    slashes(g_run);
    strip_tail(g_run);
    if (!full_path(g_run, g_run_abs, sizeof(g_run_abs))) snprintf(g_run_abs, sizeof(g_run_abs), "%s", g_run);
    snprintf(g_cache, sizeof(g_cache), "%s/cache", g_run);
    plat_port_dir_make();
    if (g_game[0] && pc_copy_mark(g_game, mark, sizeof(mark))) {
        g_copy = 1;
        pc_log("rfpc: game %s (Open-rFactor's copy, OpenRFactor.install: %s; its installer, launcher and port may write in "
               "it: the port uses its UserData, ReplayFridge and the folders its Config.ini names, as the game), own folder %s "
               "(%s: log.txt, cache)",
               g_game, mark, g_run, g_run_abs);
        pc_config_ini(1);
    } else if (g_game[0]) {
        pc_log("rfpc: game %s (read-only), own folder %s (%s)", g_game, g_run, g_run_abs);
        pc_config_ini(0);
    } else
        pc_log("rfpc: game: no GameRoot, and no folder above %s holds UIData/UI.OSC; own folder %s (%s)", pc_exe_dir(),
               g_run, g_run_abs);
}

int pc_game_root_found(void) {
    return g_game[0] != 0;
}

int pc_game_root_ok(void) {
    return g_game[0] && has_ui(g_game);
}

const char *plat_game_root(int i) {
    return i == 0 ? g_game : 0;
}

const char *plat_own_root(const char *game_root) {
    (void)game_root;
    /* An Open-rFactor copy: its own root, as the game's; the player's installation: run/, never the installation */
    return g_copy ? g_game : g_run;
}

const char *plat_port_dir(void) {
    return g_run;
}

void plat_port_dir_make(void) {
    wchar_t *w = pc_wide(g_run);
    if (w) {
        /* Its parents too (RunDir may name a folder deeper down). */
        wchar_t *p;
        for (p = w; *p; p++) {
            if ((*p == L'/' || *p == L'\\') && p > w && p[-1] != L':') {
                wchar_t c = *p;
                *p = 0;
                CreateDirectoryW(w, 0);
                *p = c;
            }
        }
        CreateDirectoryW(w, 0);
    }
    free(w);
}

const char *plat_cache_dir(void) {
    return g_cache;
}

/* The game's cursors an Open-rFactor copy keeps (its installation copies none of the game's programs: the cursor
   resources 105 to 108 of the original's rFactor.exe written as cursor files in <copy>\rfpc\cursors; launcher/install.c
   cursors_keep): game/display.c takes them when the game folder has no rFactor.exe. */
const char *plat_kept_cursors_dir(void) {
    static char dir[MAX_PATH * 3 + 32];
    char mark[MAX_PATH * 3 + 128];
    if (!g_game[0] || !pc_copy_mark(g_game, mark, sizeof(mark))) return "";
    snprintf(dir, sizeof(dir), "%s/rfpc/cursors", g_game);
    return dir;
}

/* ---- the map of the installation ---- */

/* The part of path after root and its slash, or 0 when path is not under root (no case, either slash). */
static const char *under(const char *path, const char *root) {
    size_t n = strlen(root), i;
    if (!n) return 0;
    for (i = 0; i < n; i++) {
        char a = path[i], b = root[i];
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    if (path[n] == 0) return path + n;
    if (path[n] != '/' && path[n] != '\\') return 0;
    while (path[n] == '/' || path[n] == '\\') n++;
    return path + n;
}

/* A path under <game>/UserData means run/UserData, except the controller files' folder (UserData/Controller, the
   game's ControllerDir) and the files right in it: like any other folder of the installation, they are read from the
   copy when it has them and from the installation otherwise, listed from both (a controller file added to the
   installation after the first start is offered too), and written in the copy only. */
static int is_userdata(const char *rel) {
    const char *c = rel + 9;
    if (_strnicmp(rel, "UserData", 8) != 0 || !(rel[8] == 0 || rel[8] == '/' || rel[8] == '\\')) return 0;
    if (rel[8] && _strnicmp(c, "Controller", 10) == 0 && (c[10] == 0 || ((c[10] == '/' || c[10] == '\\') && !strpbrk(c + 11, "/\\"))))
        return 0;
    return 1;
}

static int exists_w(const wchar_t *w) {
    return GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
}

enum { MAP_READ = 0, MAP_WRITE = 1 };

/* The system's path (malloc'd UTF-16) for a path of the program, through the map. */
static wchar_t *map_w(const char *path, int write) {
    const char *rel;
    char buf[MAX_PATH * 4];
    wchar_t *w;
    if (!path) return 0;
    if (g_copy || under(path, g_run_abs) || !(rel = under(path, g_game))) return pc_wide(path);
    snprintf(buf, sizeof(buf), "%s%s%s", g_run, rel[0] ? "/" : "", rel);
    if (write || is_userdata(rel)) return pc_wide(buf);
    w = pc_wide(buf);
    if (w && exists_w(w)) return w;
    free(w);
    return pc_wide(path);
}

/* ---- files: a table of the system's handles, read and written at a position of their own ----
   The reading functions are plat_sys_* (plat.h): game/modfs.c puts the mod archives of the game's Mods folder over them
   (port choice ~Mod Archives) and is the plat_open, plat_read, plat_dir_open... the common code calls. */

#define FILES_MAX 1024
typedef struct PcFile {
    HANDLE h;
    uint64_t pos;
    int append;
} PcFile;
static PcFile g_files[FILES_MAX];
static SRWLOCK g_files_lock = SRWLOCK_INIT;

static PcFile *file_of(int fd) {
    return fd >= 0 && fd < FILES_MAX && g_files[fd].h ? &g_files[fd] : 0;
}

int plat_sys_open(const char *path, int flags) {
    DWORD access = 0, disp;
    wchar_t *w = map_w(path, (flags & (PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC | PLAT_O_APPEND)) ? MAP_WRITE : MAP_READ);
    HANDLE h;
    int fd;
    if (!w) return -1;
    if (flags & PLAT_O_READ) access |= GENERIC_READ;
    if (flags & PLAT_O_WRITE) access |= GENERIC_WRITE;
    if (!access) access = GENERIC_READ;
    if ((flags & PLAT_O_CREATE) && (flags & PLAT_O_TRUNC)) disp = CREATE_ALWAYS;
    else if (flags & PLAT_O_CREATE) disp = OPEN_ALWAYS;
    else if (flags & PLAT_O_TRUNC) disp = TRUNCATE_EXISTING;
    else disp = OPEN_EXISTING;
    h = CreateFileW(w, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, disp, FILE_ATTRIBUTE_NORMAL, 0);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    AcquireSRWLockExclusive(&g_files_lock);
    for (fd = 0; fd < FILES_MAX && g_files[fd].h; fd++) {
    }
    if (fd < FILES_MAX) {
        g_files[fd].h = h;
        g_files[fd].pos = 0;
        g_files[fd].append = (flags & PLAT_O_APPEND) != 0;
    }
    ReleaseSRWLockExclusive(&g_files_lock);
    if (fd >= FILES_MAX) {
        CloseHandle(h);
        return -1;
    }
    return fd;
}

static int read_at(PcFile *f, void *buf, size_t size, uint64_t at) {
    OVERLAPPED ov;
    DWORD got = 0;
    if (size > 0x7FFFFFFF) size = 0x7FFFFFFF;
    memset(&ov, 0, sizeof(ov));
    ov.Offset = (DWORD)at;
    ov.OffsetHigh = (DWORD)(at >> 32);
    if (!ReadFile(f->h, buf, (DWORD)size, &got, &ov)) return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    return (int)got;
}

int plat_sys_read(int fd, void *buf, size_t size) {
    PcFile *f = file_of(fd);
    int n;
    if (!f) return -1;
    n = read_at(f, buf, size, f->pos);
    if (n > 0) f->pos += (uint64_t)n;
    return n;
}

int plat_sys_pread(int fd, void *buf, size_t size, uint64_t offset) {
    PcFile *f = file_of(fd);
    return f ? read_at(f, buf, size, offset) : -1;
}

int plat_write(int fd, const void *buf, size_t size) {
    PcFile *f = file_of(fd);
    OVERLAPPED ov;
    DWORD put = 0;
    if (!f) return -1;
    if (size > 0x7FFFFFFF) size = 0x7FFFFFFF;
    memset(&ov, 0, sizeof(ov));
    if (f->append) {
        ov.Offset = 0xFFFFFFFFu;
        ov.OffsetHigh = 0xFFFFFFFFu;
    } else {
        ov.Offset = (DWORD)f->pos;
        ov.OffsetHigh = (DWORD)(f->pos >> 32);
    }
    if (!WriteFile(f->h, buf, (DWORD)size, &put, &ov)) return -1;
    if (!f->append) f->pos += put;
    return (int)put;
}

int64_t plat_sys_seek(int fd, int64_t offset, int whence) {
    PcFile *f = file_of(fd);
    int64_t base = 0;
    if (!f) return -1;
    if (whence == PLAT_SEEK_CUR) {
        base = (int64_t)f->pos;
    } else if (whence == PLAT_SEEK_END) {
        LARGE_INTEGER size;
        if (!GetFileSizeEx(f->h, &size)) return -1;
        base = size.QuadPart;
    }
    if (base + offset < 0) return -1;
    f->pos = (uint64_t)(base + offset);
    return (int64_t)f->pos;
}

int plat_sys_close(int fd) {
    PcFile *f = file_of(fd);
    HANDLE h;
    if (!f) return -1;
    AcquireSRWLockExclusive(&g_files_lock);
    h = f->h;
    f->h = 0;
    ReleaseSRWLockExclusive(&g_files_lock);
    return CloseHandle(h) ? 0 : -1;
}

static void time_of(const FILETIME *ft, PlatTime *out) {
    SYSTEMTIME st;
    ULARGE_INTEGER u;
    memset(out, 0, sizeof(*out));
    if (!FileTimeToSystemTime(ft, &st)) return;
    u.LowPart = ft->dwLowDateTime;
    u.HighPart = ft->dwHighDateTime;
    out->year = st.wYear;
    out->month = st.wMonth;
    out->day = st.wDay;
    out->hour = st.wHour;
    out->minute = st.wMinute;
    out->second = st.wSecond;
    out->microsecond = (unsigned)(u.QuadPart % 10000000u / 10u);
}

static void stat_of(DWORD attr, DWORD size_hi, DWORD size_lo, const FILETIME *mtime, const FILETIME *ctime, PlatStat *out) {
    out->is_dir = (attr & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
    out->size = out->is_dir ? 0 : ((uint64_t)size_hi << 32) | size_lo;
    time_of(mtime, &out->mtime);
    time_of(ctime, &out->ctime);
}

int plat_sys_stat(const char *path, PlatStat *out) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    wchar_t *w = map_w(path, MAP_READ);
    BOOL ok = w && GetFileAttributesExW(w, GetFileExInfoStandard, &a);
    free(w);
    if (!ok) return -1;
    stat_of(a.dwFileAttributes, a.nFileSizeHigh, a.nFileSizeLow, &a.ftLastWriteTime, &a.ftCreationTime, out);
    return 0;
}

int plat_mkdir(const char *path) {
    wchar_t *w = map_w(path, MAP_WRITE);
    BOOL ok = w && CreateDirectoryW(w, 0);
    free(w);
    return ok ? 0 : -1;
}

int plat_rmdir(const char *path) {
    wchar_t *w = map_w(path, MAP_WRITE);
    BOOL ok = w && RemoveDirectoryW(w);
    free(w);
    return ok ? 0 : -1;
}

int plat_remove(const char *path) {
    wchar_t *w = map_w(path, MAP_WRITE);
    BOOL ok = w && DeleteFileW(w);
    free(w);
    return ok ? 0 : -1;
}

int plat_rename(const char *from, const char *to) {
    wchar_t *a = map_w(from, MAP_WRITE), *b = map_w(to, MAP_WRITE);
    BOOL ok = a && b && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    free(a);
    free(b);
    return ok ? 0 : -1;
}

/* ---- folders: the whole listing read at open (both sides of the map, the copy's names first) ---- */

#define DIRS_MAX 64
typedef struct PcDir {
    int used;
    PlatDirEntry *e;
    int n, at;
} PcDir;
static PcDir g_dirs[DIRS_MAX];
static SRWLOCK g_dirs_lock = SRWLOCK_INIT;

static int list_into(const wchar_t *dir, PcDir *d, int skip_known) {
    WIN32_FIND_DATAW fd;
    HANDLE h;
    size_t n = wcslen(dir);
    wchar_t *pattern = malloc((n + 3) * sizeof(wchar_t));
    int cap = d->n, found = 0;
    if (!pattern) return 0;
    memcpy(pattern, dir, n * sizeof(wchar_t));
    pattern[n] = L'/';
    pattern[n + 1] = L'*';
    pattern[n + 2] = 0;
    h = FindFirstFileW(pattern, &fd);
    free(pattern);
    if (h == INVALID_HANDLE_VALUE) return 0;
    found = 1;
    do {
        PlatDirEntry e;
        int k, dup = 0;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (!pc_utf8(fd.cFileName, e.name, sizeof(e.name))) continue;
        name_from_system(e.name, sizeof(e.name));
        if (skip_known) {
            for (k = 0; k < skip_known && !dup; k++) dup = _stricmp(d->e[k].name, e.name) == 0;
            if (dup) continue;
        }
        stat_of(fd.dwFileAttributes, fd.nFileSizeHigh, fd.nFileSizeLow, &fd.ftLastWriteTime, &fd.ftCreationTime, &e.st);
        if (d->n == cap) {
            PlatDirEntry *p = realloc(d->e, (size_t)(cap ? cap * 2 : 64) * sizeof(*p));
            if (!p) break;
            d->e = p;
            cap = cap ? cap * 2 : 64;
        }
        d->e[d->n++] = e;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

int plat_sys_dir_open(const char *path) {
    const char *rel = path ? under(path, g_game) : 0;
    PcDir d;
    int k, any = 0;
    memset(&d, 0, sizeof(d));
    if (!path) return -1;
    if (rel && !g_copy && !under(path, g_run_abs)) {
        char buf[MAX_PATH * 4];
        wchar_t *w;
        snprintf(buf, sizeof(buf), "%s%s%s", g_run, rel[0] ? "/" : "", rel);
        w = pc_wide(buf);
        if (w) any |= list_into(w, &d, 0);
        free(w);
        if (!is_userdata(rel)) {
            int known = d.n;
            w = pc_wide(path);
            if (w) any |= list_into(w, &d, known);
            free(w);
        }
    } else {
        wchar_t *w = pc_wide(path);
        if (w) any = list_into(w, &d, 0);
        free(w);
    }
    if (!any) {
        free(d.e);
        return -1;
    }
    AcquireSRWLockExclusive(&g_dirs_lock);
    for (k = 0; k < DIRS_MAX && g_dirs[k].used; k++) {
    }
    if (k < DIRS_MAX) {
        d.used = 1;
        g_dirs[k] = d;
    }
    ReleaseSRWLockExclusive(&g_dirs_lock);
    if (k == DIRS_MAX) {
        free(d.e);
        return -1;
    }
    return k;
}

int plat_sys_dir_read(int dir, PlatDirEntry *out) {
    PcDir *d = dir >= 0 && dir < DIRS_MAX && g_dirs[dir].used ? &g_dirs[dir] : 0;
    if (!d) return -1;
    if (d->at >= d->n) return 0;
    *out = d->e[d->at++];
    return 1;
}

int plat_sys_dir_close(int dir) {
    PlatDirEntry *e;
    if (dir < 0 || dir >= DIRS_MAX || !g_dirs[dir].used) return -1;
    AcquireSRWLockExclusive(&g_dirs_lock);
    e = g_dirs[dir].e;
    memset(&g_dirs[dir], 0, sizeof(g_dirs[dir]));
    ReleaseSRWLockExclusive(&g_dirs_lock);
    free(e);
    return 0;
}

int plat_space(const char *path, uint64_t *free_bytes, uint64_t *total_bytes) {
    ULARGE_INTEGER avail, total;
    wchar_t *w = map_w(path, MAP_WRITE);
    BOOL ok;
    if (!w) return 0;
    ok = GetDiskFreeSpaceExW(w, &avail, &total, 0);
    if (!ok) {
        /* A file or a folder still to make: the device of the port's folder. */
        free(w);
        w = pc_wide(g_run);
        ok = w && GetDiskFreeSpaceExW(w, &avail, &total, 0);
    }
    free(w);
    if (!ok) return 0;
    *free_bytes = avail.QuadPart;
    *total_bytes = total.QuadPart;
    return 1;
}

/* ---- the C library's opens of the common code (pc_compat.h): UTF-8 paths opened by their UTF-16 form ---- */

FILE *rfpc_fopen(const char *path, const char *mode) {
    wchar_t *w = pc_wide(path), *wm = pc_wide(mode);
    FILE *f = w && wm ? _wfopen(w, wm) : 0;
    free(w);
    free(wm);
    return f;
}

gzFile rfpc_gzopen(const char *path, const char *mode) {
    wchar_t *w = pc_wide(path);
    gzFile g = w ? gzopen_w(w, mode) : 0;
    free(w);
    return g;
}

/* ---- the profiles: the installation's UserData copied once ---- */

static int copy_tree(const wchar_t *from, const wchar_t *to, unsigned *files, uint64_t *bytes) {
    WIN32_FIND_DATAW fd;
    HANDLE h;
    size_t nf = wcslen(from), nt = wcslen(to);
    wchar_t *pattern = malloc((nf + 3) * sizeof(wchar_t));
    int ok = 1;
    if (!pattern) return 0;
    if (!CreateDirectoryW(to, 0) && GetLastError() != ERROR_ALREADY_EXISTS) {
        free(pattern);
        return 0;
    }
    memcpy(pattern, from, nf * sizeof(wchar_t));
    memcpy(pattern + nf, L"\\*", 3 * sizeof(wchar_t));
    h = FindFirstFileW(pattern, &fd);
    free(pattern);
    if (h == INVALID_HANDLE_VALUE) return 1;
    do {
        size_t nn = wcslen(fd.cFileName);
        wchar_t *a, *b;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        a = malloc((nf + nn + 2) * sizeof(wchar_t));
        b = malloc((nt + nn + 2) * sizeof(wchar_t));
        if (!a || !b) {
            free(a);
            free(b);
            ok = 0;
            break;
        }
        swprintf(a, nf + nn + 2, L"%ls\\%ls", from, fd.cFileName);
        swprintf(b, nt + nn + 2, L"%ls\\%ls", to, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ok = copy_tree(a, b, files, bytes) && ok;
        } else if (CopyFileW(a, b, FALSE)) {
            (*files)++;
            *bytes += ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            /* The copy is the program's own: never read-only (the game ships some files so). */
            SetFileAttributesW(b, GetFileAttributesW(b) & ~(DWORD)FILE_ATTRIBUTE_READONLY);
        } else {
            ok = 0;
        }
        free(a);
        free(b);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* ---- an Open-rFactor copy takes back the folders a version before kept in run/ ----
   Before 27 November 2026 the port kept a copy's profiles, as the player's installation's, in run/UserData (copied
   from the copy's UserData at its first start, then the only one it read and wrote) and its replays in
   run/ReplayFridge. In a copy the port now uses the copy's own folders: at the start, each such folder of run/ (UserData,
   ReplayFridge and the first part of the folders the copy's Config.ini names for what the game writes: SaveDir,
   ReplayDir, LogDir, ScreenShotsDir, ControllerDir) is put back at the copy's root. Nothing is removed:
   - every file of run's folder goes to the same place at the root: run's is the one the port read and wrote since its
     first start in the copy (the launcher too), so it wins; a different file of the root that it replaces is first
     moved, at its same place, into <folder>.before-<date> beside it; a file the same at the root is left; a file only
     at the root stays;
   - once every file is there, run's folder is renamed <folder>.moved-<date> (kept, put aside: the player may remove it);
     a file that could not be copied leaves run's folder as it is, for the next start. */

static int same_file(const wchar_t *a, const wchar_t *b) {
    HANDLE ha = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    HANDLE hb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    LARGE_INTEGER sa, sb;
    int same = 0;
    if (ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE && GetFileSizeEx(ha, &sa) && GetFileSizeEx(hb, &sb) && sa.QuadPart == sb.QuadPart) {
        static char x[65536], y[65536];
        DWORD nx = 0, ny = 0;
        same = 1;
        while (same && ReadFile(ha, x, sizeof(x), &nx, 0) && ReadFile(hb, y, sizeof(y), &ny, 0) && nx) same = nx == ny && !memcmp(x, y, nx);
    }
    if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
    if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    return same;
}

static void make_parents(wchar_t *path) {
    wchar_t *p;
    for (p = path; *p; p++) {
        if ((*p == L'\\' || *p == L'/') && p > path && p[-1] != L':') {
            wchar_t c = *p;
            *p = 0;
            CreateDirectoryW(path, 0);
            *p = c;
        }
    }
}

typedef struct TakeBack {
    unsigned copied, replaced, same, failed;
    const wchar_t *aside; /* <root folder>.before-<date> */
} TakeBack;

/* run's folder from, its counterpart at the root to; rel: the path under both ("" at the top) */
static void take_tree(const wchar_t *from, const wchar_t *to, const wchar_t *rel, TakeBack *t) {
    WIN32_FIND_DATAW fd;
    wchar_t pat[MAX_PATH * 2];
    HANDLE h;
    _snwprintf(pat, MAX_PATH * 2, L"%ls%ls%ls\\*", from, rel[0] ? L"\\" : L"", rel);
    pat[MAX_PATH * 2 - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t r[MAX_PATH * 2], a[MAX_PATH * 2], b[MAX_PATH * 2], c[MAX_PATH * 2];
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        _snwprintf(r, MAX_PATH * 2, L"%ls%ls%ls", rel, rel[0] ? L"\\" : L"", fd.cFileName);
        r[MAX_PATH * 2 - 1] = 0;
        _snwprintf(a, MAX_PATH * 2, L"%ls\\%ls", from, r);
        _snwprintf(b, MAX_PATH * 2, L"%ls\\%ls", to, r);
        a[MAX_PATH * 2 - 1] = b[MAX_PATH * 2 - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) take_tree(from, to, r, t);
            continue;
        }
        if (GetFileAttributesW(b) != INVALID_FILE_ATTRIBUTES) {
            if (same_file(a, b)) {
                t->same++;
                continue;
            }
            /* the root's, put aside first */
            _snwprintf(c, MAX_PATH * 2, L"%ls\\%ls", t->aside, r);
            c[MAX_PATH * 2 - 1] = 0;
            make_parents(c);
            SetFileAttributesW(b, GetFileAttributesW(b) & ~(DWORD)FILE_ATTRIBUTE_READONLY);
            if (!MoveFileExW(b, c, MOVEFILE_COPY_ALLOWED)) {
                t->failed++;
                continue;
            }
            t->replaced++;
        } else {
            make_parents(b);
        }
        if (CopyFileW(a, b, TRUE)) t->copied++;
        else t->failed++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* The first part of a folder the copy's Config.ini names ("USERDATA\LOG\" gives USERDATA), "" for an absolute one. */
static void config_top(const char *key, const char *def, char *out, size_t cap) {
    char v[MAX_PATH * 3], path[MAX_PATH * 3 + 16], line[600];
    FILE *f;
    wchar_t *w;
    size_t n;
    snprintf(v, sizeof(v), "%s", def);
    snprintf(path, sizeof(path), "%s/Config.ini", g_game);
    w = pc_wide(path);
    f = w ? _wfopen(w, L"rb") : 0;
    free(w);
    if (f) {
        n = strlen(key);
        while (fgets(line, sizeof(line), f)) {
            char *s = line, *e;
            while (*s == ' ' || *s == '\t') s++;
            if (_strnicmp(s, key, n) || (s[n] != '=' && s[n] != ' ')) continue;
            s = strchr(s, '=');
            if (!s) continue;
            s++;
            while (*s == ' ' || *s == '\t') s++;
            e = s + strcspn(s, "\r\n");
            while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
            *e = 0;
            snprintf(v, sizeof(v), "%s", s);
        }
        fclose(f);
    }
    out[0] = 0;
    if (v[0] && v[1] == ':') return;
    snprintf(out, cap, "%s", v + strspn(v, "\\/"));
    out[strcspn(out, "\\/")] = 0;
}

static void pc_copy_takes_run(void) {
    static const char *const keys[][2] = {{"SaveDir", "UserData"}, {"ReplayDir", "ReplayFridge"}, {"LogDir", "UserData"},
                                          {"ScreenShotsDir", "UserData"}, {"ControllerDir", "UserData"}};
    char tops[8][MAX_PATH], stamp[32];
    int nt = 0, i, k;
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(stamp, sizeof(stamp), "%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    snprintf(tops[nt++], MAX_PATH, "UserData");
    snprintf(tops[nt++], MAX_PATH, "ReplayFridge");
    for (i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++) {
        char t[MAX_PATH];
        int seen = 0;
        config_top(keys[i][0], keys[i][1], t, sizeof(t));
        if (!t[0] || !_stricmp(t, "cache") || !_stricmp(t, "rfpc")) continue;
        for (k = 0; k < nt; k++) seen |= !_stricmp(tops[k], t);
        if (!seen && nt < 8) snprintf(tops[nt++], MAX_PATH, "%s", t);
    }
    for (k = 0; k < nt; k++) {
        char a[MAX_PATH * 4], b[MAX_PATH * 4], c[MAX_PATH * 4], d[MAX_PATH * 4];
        wchar_t *wa, *wb, *wc, *wd;
        TakeBack t;
        DWORD at;
        snprintf(a, sizeof(a), "%s/%s", g_run_abs, tops[k]);
        wa = pc_wide(a);
        at = wa ? GetFileAttributesW(wa) : INVALID_FILE_ATTRIBUTES;
        if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) {
            free(wa);
            continue;
        }
        snprintf(b, sizeof(b), "%s/%s", g_game, tops[k]);
        snprintf(c, sizeof(c), "%s/%s.before-%s", g_game, tops[k], stamp);
        snprintf(d, sizeof(d), "%s/%s.moved-%s", g_run_abs, tops[k], stamp);
        wb = pc_wide(b);
        wc = pc_wide(c);
        wd = pc_wide(d);
        memset(&t, 0, sizeof(t));
        t.aside = wc;
        if (wb && wc && wd) {
            CreateDirectoryW(wb, 0);
            take_tree(wa, wb, L"", &t);
            if (!t.failed && MoveFileW(wa, wd))
                pc_log("rfpc: the copy's own %s: %s/%s put back at %s/%s (%u files copied, %u the same left, %u of the copy's replaced: those put "
                       "aside in %s.before-%s); run's folder kept as %s.moved-%s",
                       tops[k], g_run, tops[k], g_game, tops[k], t.copied, t.same, t.replaced, tops[k], stamp, tops[k], stamp);
            else
                pc_log("rfpc: the copy's own %s: %u files of %s/%s could not be put back at %s/%s (%u copied): run's folder kept as it is, the next "
                       "start tries again",
                       tops[k], t.failed, g_run, tops[k], g_game, tops[k], t.copied);
        }
        free(wa);
        free(wb);
        free(wc);
        free(wd);
    }
}

void pc_userdata_setup(void) {
    char path[MAX_PATH * 4];
    wchar_t *mine, *part, *theirs;
    unsigned files = 0;
    uint64_t bytes = 0;
    if (g_copy) {
        /* the copy's own UserData is used where it is (plat_own_root): nothing to copy; a version before's run/ given back */
        pc_copy_takes_run();
        return;
    }
    snprintf(path, sizeof(path), "%s/UserData", g_run);
    mine = pc_wide(path);
    if (!mine || exists_w(mine)) {
        free(mine);
        return;
    }
    snprintf(path, sizeof(path), "%s/UserData.part", g_run);
    part = pc_wide(path);
    snprintf(path, sizeof(path), "%s/UserData", g_game);
    theirs = pc_wide(path);
    if (part && theirs) {
        /* Made beside its place, then put in it: an interrupted copy is made again at the next start. */
        int ok = copy_tree(theirs, part, &files, &bytes);
        if (ok && MoveFileW(part, mine)) {
            pc_log("rfpc: first start: UserData copied from %s/UserData to %s/UserData (%u files, %u KiB); the installation's is never written",
                   g_game, g_run, files, (unsigned)(bytes / 1024u));
        } else {
            pc_log("rfpc: first start: the copy of %s/UserData failed (%u files copied); it is made again at the next start", g_game, files);
        }
    }
    free(mine);
    free(part);
    free(theirs);
}
