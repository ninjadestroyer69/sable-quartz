/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What netfuzz's targets of step 4 link against without the platform: game/netgate.c's sockets (never called by its
   readers, which are all the fuzz reaches) and common.c's str_copy. */
#include "plat.h"

#include <string.h>

void str_copy(char *dst, size_t dst_size, const char *src) {
    size_t n;
    if (!dst || !dst_size) return;
    n = src ? strlen(src) : 0;
    if (n >= dst_size) n = dst_size - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

int plat_udp_open(const PlatAddr *at, int flags) {
    (void)at;
    (void)flags;
    return -1;
}

int plat_udp_send(int sock, const PlatAddr *to, const void *data, int size) {
    (void)sock;
    (void)to;
    (void)data;
    (void)size;
    return -1;
}

int plat_udp_recv(int sock, PlatAddr *from, void *buf, int cap) {
    (void)sock;
    (void)from;
    (void)buf;
    (void)cap;
    return -1;
}

void plat_udp_close(int sock) {
    (void)sock;
}

int plat_random(void *out, size_t n) {
    memset(out, 7, n);
    return 1;
}

int plat_net_gateway(PlatAddr *gateway, PlatAddr *local) {
    (void)gateway;
    (void)local;
    return 0;
}

int plat_net_gateway6(PlatAddr *gateway, PlatAddr *local) {
    (void)gateway;
    (void)local;
    return 0;
}

int plat_tcp_connect(const PlatAddr *to) {
    (void)to;
    return -1;
}

int plat_tcp_state(int h) {
    (void)h;
    return -1;
}

int plat_tcp_send(int h, const void *data, int n) {
    (void)h;
    (void)data;
    (void)n;
    return -1;
}

int plat_tcp_recv(int h, void *buf, int cap) {
    (void)h;
    (void)buf;
    (void)cap;
    return -1;
}

void plat_tcp_close(int h) {
    (void)h;
}
