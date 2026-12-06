/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "plat_android.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>

typedef struct DirWrap { DIR *d; char path[1024]; } DirWrap;

static int is_abs_path(const char *p) { return p && p[0] == '/'; }

static void norm_slashes(char *s) { for (; s && *s; s++) if (*s == '\\') *s = '/'; }

static void join_path(char *out, size_t cap, const char *a, const char *b) {
    if (!a || !*a) { snprintf(out, cap, "%s", b ? b : ""); return; }
    if (!b || !*b) { snprintf(out, cap, "%s", a); return; }
    if (is_abs_path(b)) { snprintf(out, cap, "%s", b); return; }
    snprintf(out, cap, "%s/%s", a, b);
}

static void resolve_path(const char *path, char *out, size_t cap) {
    const char *gr = android_game_root();
    const char *rr = android_run_root();
    char tmp[1024];
    if (!path) { out[0]=0; return; }
    if (is_abs_path(path)) {
        snprintf(out, cap, "%s", path);
        norm_slashes(out);
        return;
    }
    /* prefer run/own root for writable/loadable user files */
    join_path(tmp, sizeof(tmp), rr, path);
    if (access(tmp, F_OK) == 0) { snprintf(out, cap, "%s", tmp); norm_slashes(out); return; }
    join_path(tmp, sizeof(tmp), gr, path);
    snprintf(out, cap, "%s", tmp);
    norm_slashes(out);
}

static void resolve_sys_path(const char *path, char *out, size_t cap) {
    const char *gr = android_game_root();
    if (!path) { out[0]=0; return; }
    if (is_abs_path(path)) snprintf(out, cap, "%s", path);
    else join_path(out, cap, gr, path);
    norm_slashes(out);
}

void android_fs_init(void) {
    /* ensure run tree mirrors basic dirs lazily; game data stays read-only */
}

static int open_impl(const char *path, int flags, int sys_only) {
    char rp[1024];
    int fd, of = 0;
    static unsigned long opens;
    static uint64_t t0;
    if (sys_only) resolve_sys_path(path, rp, sizeof(rp));
    else resolve_path(path, rp, sizeof(rp));
    if (flags & PLAT_O_WRITE) of |= O_RDWR;
    else of |= O_RDONLY;
    if (flags & PLAT_O_CREATE) of |= O_CREAT;
    if (flags & PLAT_O_TRUNC) of |= O_TRUNC;
    if (flags & PLAT_O_APPEND) of |= O_APPEND;
    fd = open(rp, of, 0644);
    /* TASK036: progress every 2000 opens, in Download/MFactor-log.txt (via android_log).
       Tells "still loading" from "stuck": the count and the seconds keep moving or they stop. */
    {
        uint64_t now = SDL_GetTicksNS();
        if (!t0) t0 = now;
        if ((++opens % 2000) == 0)
            android_log("fs: %lu file opens, %.1f s elapsed, last: %s", opens, (double)(now - t0) / 1e9, rp);
    }
    if (fd < 0) {
        /* TASK033: log the exact I/O failure (path + errno) for the first failures */
        static int logged;
        if (logged < 40) {
            logged++;
            android_log("rfandroid: open FAILED: %s (errno=%d %s)", rp, errno, strerror(errno));
        }
    }
    return fd; /* negative on fail as plat expects */
}

int plat_sys_open(const char *path, int flags) { return open_impl(path, flags, 1); }
int plat_sys_read(int fd, void *buf, size_t size) { ssize_t r = read(fd, buf, size); return (int)r; }
int plat_sys_pread(int fd, void *buf, size_t size, uint64_t offset) { ssize_t r = pread(fd, buf, size, (off_t)offset); return (int)r; }
int64_t plat_sys_seek(int fd, int64_t offset, int whence) { int w = SEEK_SET; if (whence == PLAT_SEEK_CUR) w = SEEK_CUR; else if (whence == PLAT_SEEK_END) w = SEEK_END; return (int64_t)lseek(fd, (off_t)offset, w); }
int plat_sys_close(int fd) { return close(fd); }
int plat_write(int fd, const void *buf, size_t size) { ssize_t r = write(fd, buf, size); return (int)r; }

static int stat_impl(const char *path, PlatStat *out, int sys_only) {
    char rp[1024]; struct stat st;
    if (sys_only) resolve_sys_path(path, rp, sizeof(rp)); else resolve_path(path, rp, sizeof(rp));
    if (stat(rp, &st) != 0) return -1;
    if (out) {
        memset(out, 0, sizeof(*out));
        out->is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        out->size = (uint64_t)st.st_size;
        /* leave times zero (not critical for boot) */
    }
    return 0;
}
int plat_sys_stat(const char *path, PlatStat *out) { return stat_impl(path, out, 1); }

int plat_mkdir(const char *path) { char rp[1024]; resolve_path(path,rp,sizeof(rp)); return mkdir(rp,0755)==0?0:-1; }
int plat_rmdir(const char *path) { char rp[1024]; resolve_path(path,rp,sizeof(rp)); return rmdir(rp)==0?0:-1; }
int plat_remove(const char *path) { char rp[1024]; resolve_path(path,rp,sizeof(rp)); return unlink(rp)==0?0:-1; }
int plat_rename(const char *from, const char *to) {
    char a[1024], b[1024]; resolve_path(from,a,sizeof(a)); resolve_path(to,b,sizeof(b));
    return rename(a,b)==0?0:-1;
}

static int dir_store_add(DirWrap *dw);
static DirWrap *dir_store_get(int h);
static void dir_store_del(int h);

static int dir_open_impl(const char *path, int sys_only) {
    char rp[1024]; DirWrap *dw;
    if (sys_only) resolve_sys_path(path,rp,sizeof(rp)); else resolve_path(path,rp,sizeof(rp));
    dw = (DirWrap*)calloc(1,sizeof(DirWrap));
    if(!dw) return -1;
    snprintf(dw->path,sizeof(dw->path),"%s",rp);
    dw->d = opendir(rp);
    if(!dw->d){ free(dw); return -1; }
    return dir_store_add(dw);
}

#define DIR_MAX 256
static DirWrap *g_dirs[DIR_MAX];
static int dir_store_add(DirWrap *dw){ int i; for(i=1;i<DIR_MAX;i++) if(!g_dirs[i]){ g_dirs[i]=dw; return i; } return -1; }
static DirWrap *dir_store_get(int h){ if(h<=0||h>=DIR_MAX) return NULL; return g_dirs[h]; }
static void dir_store_del(int h){ if(h>0&&h<DIR_MAX) g_dirs[h]=NULL; }

int plat_sys_dir_open(const char *path) { return dir_open_impl(path,1); }

static int dir_read_impl(int dir, PlatDirEntry *out) {
    DirWrap *dw = dir_store_get(dir);
    struct dirent *de;
    char full[1280];
    struct stat st;
    if(!dw||!dw->d) return -1;
    for(;;){
        de = readdir(dw->d);
        if(!de) return 0;
        if(strcmp(de->d_name, ".")==0 || strcmp(de->d_name,"..")==0) continue;
        break;
    }
    memset(out,0,sizeof(*out));
    snprintf(out->name, sizeof(out->name), "%s", de->d_name);
    snprintf(full,sizeof(full), "%s/%s", dw->path, de->d_name);
    if(stat(full,&st)==0){
        out->st.is_dir = S_ISDIR(st.st_mode)?1:0;
        out->st.size = (uint64_t)st.st_size;
    }
    return 1;
}
int plat_sys_dir_read(int dir, PlatDirEntry *out) { return dir_read_impl(dir,out); }

static int dir_close_impl(int dir){
    DirWrap *dw = dir_store_get(dir);
    if(!dw) return -1;
    if(dw->d) closedir(dw->d);
    dir_store_del(dir);
    free(dw);
    return 0;
}
int plat_sys_dir_close(int dir) { return dir_close_impl(dir); }
