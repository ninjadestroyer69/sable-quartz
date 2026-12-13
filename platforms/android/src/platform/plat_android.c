/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "plat_android.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <pthread.h>
#include <semaphore.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <android/log.h>

static char g_game_root[1024];
static char g_run_root[1024];
static char g_port_dir[1024];
static char g_cache_dir[1024];
static char g_pit_dir[1024];
static char g_weather_dir[1024];
static char g_themes_dir[1024];
static char g_steer_dir[1024];
static char g_steer_pack_dir[1024];
static char g_wipers_dir[1024];
static char g_mods_disabled[512];
static char g_showroom[512];
static char g_cmdline[1024];
static void (*g_at_exit[8])(void);
static int g_at_exit_n;
static int g_close_asked;
static int g_close_hold;
static uint64_t g_boot_ns;

/* TASK036: the engine's log and the platform log are mirrored to a plain text
   file the user can open and send without a PC. It lives in Download/, outside
   any rFactor folder, and never touches game data. */
#define MF_LOG_FILE "/storage/emulated/0/Download/MFactor-log.txt"
static FILE *g_logf;
static unsigned g_log_attempts;
static unsigned g_log_lines;
static int g_log_rotated;

static void mf_log_file(const char *line) {
    if (!g_logf) {
        /* Before the first successful open, retry every 100 calls (All files access may be granted late). */
        if (g_log_attempts++ % 100 != 0) return;
        if (!g_log_rotated) {
            /* keep the previous run's log: a crash report must survive the next launch */
            g_log_rotated = 1;
            rename(MF_LOG_FILE, MF_LOG_FILE "-prev.txt");
        }
        g_logf = fopen(MF_LOG_FILE, "w");
        if (!g_logf) return;
    }
    g_log_lines++;
    fputs(line, g_logf);
    fputc('\n', g_logf);
    fflush(g_logf); /* flushed per line: a hang still leaves the last lines on disk */
}

void android_log_line(const char *line) { if (line) mf_log_file(line); }
/* TASK035: a crash leaves its signal and the last operation in the log
   (the app dies with no other trace on the device). The GLES backend keeps
   g_last_op updated around every draw and target switch. */
char g_last_op[256] = "startup";
static void mf_crash_handler(int sig, siginfo_t *si, void *uc) {
    char line[512];
    int k, fd;
    (void)uc;
    fd = open(MF_LOG_FILE, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd >= 0) {
        k = snprintf(line, sizeof(line), "CRASH: signal %d (%s) addr %p last: %s\n", sig,
                     sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGBUS ? "SIGBUS" :
                     sig == SIGILL ? "SIGILL" : sig == SIGFPE ? "SIGFPE" : "other", si ? si->si_addr : 0,
                     g_last_op);
        if (k > 0) { ssize_t r = write(fd, line, (size_t)k); (void)r; }
        fsync(fd);
        close(fd);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}
static void mf_crash_handlers(void) {
    static int done;
    struct sigaction sa;
    if (done) return;
    done = 1;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = mf_crash_handler;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
}

void plat_log_echo(const char *line) { if (line) mf_log_file(line); }
void android_log(const char *fmt, ...) {
    va_list ap;
    char buf[1024];
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s\n", buf);
    __android_log_print(ANDROID_LOG_INFO, "MFactor", "%s", buf);
    mf_log_file(buf);
}

const char *android_game_root(void) { return g_game_root; }
const char *android_run_root(void) { return g_run_root; }
const char *android_port_dir(void) { return g_port_dir; }

static void ensure_dir(const char *p) { if (p && *p) mkdir(p, 0755); }

/* TASK033: the app's private dir. In the Android app HOME is unset and the
   Termux home is not writable by the app (different UID), so probe the
   package's own files directory. In Termux, HOME is used as before. */
static const char *android_private_dir(void) {
    static char buf[512];
    const char *home = getenv("HOME");
    if (home && *home) { snprintf(buf, sizeof(buf), "%s", home); return buf; }
    if (buf[0]) return buf;
    {
        const char *cands[] = {
            "/data/user/0/com.mfactor.openrfactor/files",
            "/data/data/com.mfactor.openrfactor/files",
        };
        unsigned i;
        for (i = 0; i < sizeof(cands)/sizeof(cands[0]); i++) {
            if (access(cands[i], W_OK | X_OK) == 0) { snprintf(buf, sizeof(buf), "%s", cands[i]); return buf; }
        }
        snprintf(buf, sizeof(buf), "%s", cands[0]);
    }
    return buf;
}

/* Read the first line of a small file (the Java side's selected game root). */
static int read_line_file(const char *path, char *out, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    out[0] = 0;
    if (fgets(out, (int)cap, f)) {
        size_t len = strlen(out);
        while (len > 0 && (out[len-1] == '\n' || out[len-1] == '\r')) out[--len] = 0;
    }
    fclose(f);
    return out[0] != 0;
}

void android_paths_init(void) {
    const char *home = android_private_dir();
    const char *gr = getenv("RF_GAME_ROOT");
    g_game_root[0] = 0;
    if (gr && *gr) {
        snprintf(g_game_root, sizeof(g_game_root), "%s", gr);
        android_log("rfandroid: game_root from RF_GAME_ROOT=%s", gr);
    } else {
        /* Java writes the SAF-selected root to files/game_root_path (TASK033). */
        char fallback_path[1024];
        snprintf(fallback_path, sizeof(fallback_path), "%s/game_root_path", home);
        if (read_line_file(fallback_path, g_game_root, sizeof(g_game_root))) {
            android_log("rfandroid: game_root from %s: %s", fallback_path, g_game_root);
        } else {
            /* Older layout kept it under .openrfactor/. */
            snprintf(fallback_path, sizeof(fallback_path), "%s/.openrfactor/game_root_path", home);
            if (read_line_file(fallback_path, g_game_root, sizeof(g_game_root))) {
                android_log("rfandroid: game_root from %s: %s", fallback_path, g_game_root);
            }
        }
        if (!g_game_root[0]) {
            snprintf(g_game_root, sizeof(g_game_root), "%s", "/storage/emulated/0/Download/rFactor");
            android_log("rfandroid: game_root default: %s", g_game_root);
        }
    }
    snprintf(g_port_dir, sizeof(g_port_dir), "%s/.openrfactor", home);
    snprintf(g_run_root, sizeof(g_run_root), "%s/run", g_port_dir);
    snprintf(g_cache_dir, sizeof(g_cache_dir), "%s/cache", g_port_dir);
    snprintf(g_pit_dir, sizeof(g_pit_dir), "%s/pitcrew", g_port_dir);
    snprintf(g_weather_dir, sizeof(g_weather_dir), "%s/weather", g_port_dir);
    snprintf(g_themes_dir, sizeof(g_themes_dir), "%s/themes", g_port_dir);
    snprintf(g_steer_dir, sizeof(g_steer_dir), "%s/Steering", g_port_dir);
    snprintf(g_steer_pack_dir, sizeof(g_steer_pack_dir), "%s/steeringpack", g_port_dir);
    snprintf(g_wipers_dir, sizeof(g_wipers_dir), "%s/Wipers", g_port_dir);
    g_mods_disabled[0] = 0;
    g_showroom[0] = 0;
    ensure_dir(g_port_dir); ensure_dir(g_run_root); ensure_dir(g_cache_dir);
    ensure_dir(g_pit_dir); ensure_dir(g_weather_dir); ensure_dir(g_themes_dir);
    ensure_dir(g_steer_dir); ensure_dir(g_steer_pack_dir); ensure_dir(g_wipers_dir);
}

int plat_id(void) { return PLAT_PC; /* reuse PC data/profile layout semantics */ }

void plat_start(void) {
    g_boot_ns = (uint64_t)SDL_GetTicksNS();
#ifdef MF_BUILD_SHA
    android_log("MFactor build: %s", MF_BUILD_SHA);
#endif
    mf_crash_handlers();
    android_paths_init();
    android_fs_init();
    android_input_init();
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_EVENTS)) {
        android_log("SDL_Init failed: %s", SDL_GetError());
    }
    android_log("rfandroid: game_root=%s (env: %s)", g_game_root, getenv("RF_GAME_ROOT") ? "set" : "not set");
    android_log("rfandroid: run_root=%s", g_run_root);
    /* Runtime diagnostics for game-root detection (TASK033) */
    {
        char uipath[1200];
        int root_ok = access(g_game_root, R_OK | X_OK) == 0;
        android_log("rfandroid: root readable: %s (errno=%d %s)", root_ok ? "YES" : "NO", root_ok ? 0 : errno, root_ok ? "" : strerror(errno));
        snprintf(uipath, sizeof(uipath), "%s/UIData", g_game_root);
        {
            DIR *d = opendir(uipath);
            if (!d) {
                android_log("rfandroid: UIData opendir FAILED: %s (errno=%d %s)", uipath, errno, strerror(errno));
            } else {
                struct dirent *de;
                int n = 0, ui_osc_found = 0;
                char ui_osc_name[256] = "";
                while ((de = readdir(d)) != NULL) {
                    n++;
                    if (strcasecmp(de->d_name, "UI.OSC") == 0) {
                        ui_osc_found = 1;
                        snprintf(ui_osc_name, sizeof(ui_osc_name), "%s", de->d_name);
                    }
                }
                closedir(d);
                android_log("rfandroid: UIData opendir OK: %s (%d entries, UI.OSC %s: %s)", uipath, n, ui_osc_found ? "found" : "NOT found", ui_osc_found ? ui_osc_name : "");
            }
        }
        {
            char osc[1400];
            int fd;
            snprintf(osc, sizeof(osc), "%s/UIData/UI.OSC", g_game_root);
            fd = open(osc, O_RDONLY);
            if (fd < 0) {
                android_log("rfandroid: UI.OSC open FAILED: %s (errno=%d %s)", osc, errno, strerror(errno));
            } else {
                struct stat st;
                if (fstat(fd, &st) == 0)
                    android_log("rfandroid: UI.OSC open OK: %s (%lld bytes)", osc, (long long)st.st_size);
                close(fd);
            }
        }
    }
}

void plat_at_exit(void (*fn)(void)) { if (fn && g_at_exit_n < (int)(sizeof(g_at_exit)/sizeof(g_at_exit[0]))) g_at_exit[g_at_exit_n++] = fn; }

void plat_exit(void) {
    int i;
    android_audio_shutdown();
    for (i = g_at_exit_n - 1; i >= 0; i--) if (g_at_exit[i]) g_at_exit[i]();
    SDL_Quit();
    exit(0);
}
void plat_exit_now(void) { _exit(0); }
void plat_message_box(const char *title, const char *text) { android_log("MSGBOX %s: %s", title ? title : "", text ? text : ""); }
const char *plat_emulator_words(void) { return 0; }
const char *plat_command_line(void) { return g_cmdline; }
uint32_t plat_tick_ms(void) { return (uint32_t)SDL_GetTicks(); }

const char *plat_game_root(int i) { return (i == 0) ? g_game_root : NULL; }
const char *plat_own_root(const char *game_root) { (void)game_root; return g_run_root; }
const char *plat_port_dir(void) { return g_port_dir; }
void plat_port_dir_make(void) { ensure_dir(g_port_dir); }
const char *plat_cache_dir(void) { return g_cache_dir; }
const char *plat_pit_crew_dir(void) { return g_pit_dir; }
const char *plat_weather_dir(void) { return g_weather_dir; }
const char *plat_themes_dir(void) { return g_themes_dir; }
const char *plat_menu_theme(void) { return ""; }
const char *plat_steering_dir(void) { return g_steer_dir; }
const char *plat_steering_pack_dir(void) { return g_steer_pack_dir; }
const char *plat_wipers_dir(void) { return g_wipers_dir; }
const char *plat_mods_disabled(void) { return g_mods_disabled; }
const char *plat_showroom(void) { return g_showroom; }

int plat_space(const char *path, uint64_t *free_bytes, uint64_t *total_bytes) {
    (void)path; if (free_bytes) *free_bytes = 0; if (total_bytes) *total_bytes = 0; return 0;
}

long long plat_unix_time(void) { return (long long)time(NULL); }
void plat_local_date(PlatDate *out) {
    time_t t = time(NULL); struct tm tm;
    localtime_r(&t, &tm);
    memset(out, 0, sizeof(*out));
    out->year = tm.tm_year + 1900; out->month = tm.tm_mon + 1; out->day = tm.tm_mday;
    out->hour = tm.tm_hour; out->minute = tm.tm_min; out->second = tm.tm_sec;
}

/* threads/sema/mutex */
int thread_core_count(void) { long n = sysconf(_SC_NPROCESSORS_ONLN); return n > 0 ? (int)n : 1; }
typedef struct { void (*fn)(void*); void *arg; } thwrap;
static void *th_main(void *p) { thwrap *w=(thwrap*)p; void (*fn)(void*)=w->fn; void *a=w->arg; free(w); fn(a); return NULL; }
int thread_create(Thread *t, const char *name, void (*fn)(void *arg), void *arg, int core, int stack_bytes) {
    (void)name; (void)core; (void)stack_bytes;
    pthread_t *pt = (pthread_t*)malloc(sizeof(pthread_t)); thwrap *w=(thwrap*)malloc(sizeof(thwrap));
    if(!pt||!w){free(pt);free(w); if(t) t->id=0; return -1;} w->fn=fn; w->arg=arg;
    if(pthread_create(pt,NULL,th_main,w)!=0){free(pt);free(w); if(t) t->id=0; return -1;} t->id=(intptr_t)pt; return 0;
}
int thread_create_prio(Thread *t, const char *name, void (*fn)(void *arg), void *arg, int core, int stack_bytes, int prio) {
    (void)prio; return thread_create(t,name,fn,arg,core,stack_bytes);
}
void thread_join(Thread *t) { if(!t||!t->id) return; pthread_t *pt=(pthread_t*)t->id; pthread_join(*pt,NULL); free(pt); t->id=0; }
void thread_pin_self(int core) { (void)core; }
int thread_self_is(const Thread *t) { return t && t->id && pthread_equal(*(pthread_t*)t->id, pthread_self()); }
intptr_t thread_self_id(void) { return (intptr_t)pthread_self(); }
uint64_t thread_now_us(void) { return (uint64_t)SDL_GetTicksNS() / 1000ull; }
void thread_sleep_us(unsigned us) { if (us > 0) SDL_DelayNS((Uint64)us * 1000ull); }

static __thread unsigned long long g_rand_tls = 88172645463325252ull;
unsigned long long *thread_rand_state(void) { return &g_rand_tls; }
void thread_state_get(ThreadState *out) { if(out){ out->fpscr=0; out->rand_next=g_rand_tls; } }
void thread_state_set(const ThreadState *in) { if(in){ g_rand_tls = in->rand_next ? in->rand_next : 1; } }

int thread_sema_create(ThreadSema *s, const char *name, int initial) { (void)name; sem_t *m=(sem_t*)calloc(1,sizeof(sem_t)); if(!m) return -1; if(sem_init(m,0,(unsigned)(initial<0?0:initial))!=0){free(m); s->id=0; return -1;} s->id=(intptr_t)m; return 0; }
void thread_sema_wait(ThreadSema *s) { if(s&&s->id) while(sem_wait((sem_t*)s->id)!=0 && errno==EINTR){} }
void thread_sema_post(ThreadSema *s) { if(s&&s->id) sem_post((sem_t*)s->id); }
void thread_sema_free(ThreadSema *s) { if(s&&s->id){ sem_destroy((sem_t*)s->id); free((void*)s->id); s->id=0; } }
int thread_mutex_create(ThreadMutex *m, const char *name) { (void)name; pthread_mutex_t *p=(pthread_mutex_t*)calloc(1,sizeof(pthread_mutex_t)); if(!p) return -1; if(pthread_mutex_init(p,NULL)!=0){free(p); m->id=0; return -1;} m->id=(intptr_t)p; return 0; }
void thread_mutex_lock(ThreadMutex *m) { if(m&&m->id) pthread_mutex_lock((pthread_mutex_t*)m->id); }
void thread_mutex_unlock(ThreadMutex *m) { if(m&&m->id) pthread_mutex_unlock((pthread_mutex_t*)m->id); }
void thread_mutex_free(ThreadMutex *m) { if(m&&m->id){ pthread_mutex_destroy((pthread_mutex_t*)m->id); free((void*)m->id); m->id=0; } }

/* memory */
size_t plat_mem_free(void) { return 256*1024*1024; }
size_t plat_mem_large(void) { return 256*1024*1024; }
size_t plat_heap_used(void) { return 0; }
size_t plat_heap_size(void) { return 256*1024*1024; }
int plat_heap_info(PlatHeap *out) { if(!out) return 0; memset(out,0,sizeof(*out)); out->size=plat_heap_size(); out->in_use=plat_heap_used(); out->free_bytes=out->size; return 1; }
void plat_large_info(PlatLarge *out) { if(!out) return; memset(out,0,sizeof(*out)); out->size=256*1024*1024; }
void *plat_heap_alloc(size_t size) { return malloc(size); }
void plat_heap_free(void *p, size_t size) { (void)size; free(p); }
void *plat_aligned_alloc(size_t align, size_t size) { void *p=NULL; if(posix_memalign(&p, align?align:16, size)!=0) return NULL; return p; }
void plat_aligned_free(void *p) { free(p); }
void *plat_large_malloc(size_t size) { return malloc(size); }
void *plat_mspace_create(void *block, size_t size) { (void)block; (void)size; return (void*)1; /* opaque marker; we use system malloc */ }
void plat_mspace_destroy(void *m) { (void)m; }
void *plat_mspace_malloc(void *m, size_t size) { (void)m; return malloc(size); }
void *plat_mspace_realloc(void *m, void *p, size_t size) { (void)m; return realloc(p,size); }
void plat_mspace_free(void *m, void *p) { (void)m; free(p); }
int plat_block_range(uintptr_t addr, uintptr_t *lo, uintptr_t *hi) { (void)addr; if(lo)*lo=0; if(hi)*hi=0; return 0; }
size_t plat_block_size(void *p) { (void)p; return 0; }

/* close hold */
void plat_close_hold(int hold) { g_close_hold = hold ? 1 : 0; (void)g_close_asked; }
int plat_close_asked(void) { int a=g_close_asked; g_close_asked=0; return a; }
void android_request_close(void) { if(g_close_hold) g_close_asked = 1; }

/* window/input stubs implemented in plat_android_input.c */
int plat_dedicated(void) { return 0; }

/* audio */
static SDL_AudioStream *g_audio;
static int g_audio_frames = 512;
int plat_audio_open(int rate, int frames) {
    SDL_AudioSpec spec;
    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
        SDL_InitSubSystem(SDL_INIT_AUDIO);
    }
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = rate;
    g_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (!g_audio) {
        android_log("audio open failed: %s", SDL_GetError());
        return 0;
    }
    g_audio_frames = frames > 0 ? frames : 512;
    SDL_ResumeAudioStreamDevice(g_audio);
    android_log("audio opened: rate=%d frames=%d", rate, g_audio_frames);
    return 1;
}
void plat_audio_write(const int16_t *block) {
    int block_bytes;
    if (!g_audio || !block) return;
    block_bytes = g_audio_frames * 2 * (int)sizeof(int16_t);
    while (g_audio && SDL_GetAudioStreamQueued(g_audio) > block_bytes * 3) {
        SDL_Delay(2);
    }
    if (g_audio) {
        SDL_PutAudioStreamData(g_audio, block, block_bytes);
    }
}
void plat_audio_close(void) { android_audio_shutdown(); }
void android_audio_shutdown(void) { if (g_audio) { SDL_DestroyAudioStream(g_audio); g_audio = NULL; } }
