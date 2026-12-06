/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the readers under test reach of the rest of the port, answered here without a file or a thread: no file is
   found (a reader given a buffer reads only it), the port's choices at their PC values' defaults, a job run in place. */
#include "fsutil.h"
#include "hlsl.h"
#include "jobs.h"
#include "plat.h"
#include "port.h"
#include "shaders.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

int plat_open(const char *path, int flags) {
    (void)path, (void)flags;
    return -1;
}
int plat_read(int fd, void *buf, size_t size) {
    (void)fd, (void)buf, (void)size;
    return -1;
}
int plat_pread(int fd, void *buf, size_t size, uint64_t offset) {
    (void)fd, (void)buf, (void)size, (void)offset;
    return -1;
}
int64_t plat_seek(int fd, int64_t offset, int whence) {
    (void)fd, (void)offset, (void)whence;
    return -1;
}
int plat_close(int fd) {
    (void)fd;
    return 0;
}
int plat_stat(const char *path, PlatStat *out) {
    (void)path, (void)out;
    return -1;
}
/* The input of a target whose reader opens its file by name (the AIW beside a GDB, a mod's shaders): filefuzz.c sets it
   around the call; no file otherwise. */
const uint8_t *g_ff_in;
size_t g_ff_in_n;

int read_file(const char *path, uint8_t **out, size_t *out_size) {
    (void)path;
    if (!g_ff_in) return 0;
    *out = malloc(g_ff_in_n + 1);
    memcpy(*out, g_ff_in, g_ff_in_n);
    (*out)[g_ff_in_n] = 0;
    *out_size = g_ff_in_n;
    return 1;
}
int shaders_read_file(const char *name, uint8_t **out, size_t *size) {
    return read_file(name, out, size);
}
int resolve_from(const char *base, const char *rel, char *out, size_t cap) {
    (void)base, (void)rel, (void)out, (void)cap;
    return 0;
}
int dir_list(const char *dir, char **names) {
    (void)dir, (void)names;
    return 0;
}
unsigned modfs_generation(void) {
    return 0;
}
void jobs_run(Jobs *jobs, void (*fn)(void *arg, int item), void *arg, int count) {
    int i;
    (void)jobs;
    for (i = 0; i < count; i++) fn(arg, i);
}
float port_fixed(PortChoice c) {
    (void)c;
    return 0;
}
float port_value(PortChoice c) {
    (void)c;
    return 0;
}
int shader_level_pick(const GmtMaterial *m) {
    (void)m;
    return 0;
}
uint64_t thread_now_us(void) {
    return (uint64_t)clock() * 1000000u / CLOCKS_PER_SEC;
}
int port_on(PortChoice c) {
    (void)c;
    return 0;
}
size_t plat_heap_size(void) {
    return 0;
}
size_t plat_heap_used(void) {
    return 0;
}
void *plat_large_malloc(size_t size) {
    return malloc(size);
}
