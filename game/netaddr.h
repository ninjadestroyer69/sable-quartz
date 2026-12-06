/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "plat.h"

#include <stdio.h>
#include <string.h>

/* The network's addresses in both families (plat.h's PlatAddr: IPv4 in its first 4 bytes, or IPv6 in its 16), for the
   multiplayer's common code (net.c, netdht.c, netfind.c, netgate.c; docs/MULTIPLAYER.md, "Step 4: IPv6"): compared,
   classed, written and read the same way everywhere. Header only: the tools that build a part of the network (netfuzz,
   dhtlab) need no other file. */

static inline int na_len(const PlatAddr *a) {
    return a->v6 ? 16 : 4;
}

/* The same machine (family and address). */
static inline int na_host_eq(const PlatAddr *a, const PlatAddr *b) {
    return a->v6 == b->v6 && memcmp(a->ip, b->ip, (size_t)na_len(a)) == 0;
}

/* The same machine and port. */
static inline int na_eq(const PlatAddr *a, const PlatAddr *b) {
    return a->port == b->port && na_host_eq(a, b);
}

static inline int na_zero(const PlatAddr *a) {
    int k;
    for (k = 0; k < na_len(a); k++) {
        if (a->ip[k]) return 0;
    }
    return 1;
}

/* The loopback: 127.0.0.0/8, ::1. */
static inline int na_loopback(const PlatAddr *a) {
    static const unsigned char one[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    return a->v6 ? memcmp(a->ip, one, 16) == 0 : a->ip[0] == 127;
}

/* An address of the Internet another machine can reach: IPv4 but 0/8, the loopback and 224/3; IPv6's global unicast
   2000::/3 but the documentation's 2001:db8::/32 (the link's own fe80::/10, the local networks' fc00::/7, the loopback,
   the multicast ff00::/8 and the IPv4-mapped ::ffff:0:0/96 are not). */
static inline int na_public(const PlatAddr *a) {
    if (!a->v6) return a->ip[0] != 0 && a->ip[0] != 127 && a->ip[0] < 224;
    if ((a->ip[0] & 0xE0) != 0x20) return 0;
    return !(a->ip[0] == 0x20 && a->ip[1] == 0x01 && a->ip[2] == 0x0D && a->ip[3] == 0xB8);
}

/* A local network's or the link's own address, which no Internet node can reach: IPv4's 10/8, 172.16/12, 192.168/16,
   169.254/16, 100.64/10 (a provider's shared space); IPv6's fe80::/10 and fc00::/7. */
static inline int na_private(const PlatAddr *a) {
    const unsigned char *ip = a->ip;
    if (a->v6) return (ip[0] == 0xFE && (ip[1] & 0xC0) == 0x80) || (ip[0] & 0xFE) == 0xFC;
    return ip[0] == 10 || (ip[0] == 172 && (ip[1] & 0xF0) == 16) || (ip[0] == 192 && ip[1] == 168) || (ip[0] == 169 && ip[1] == 254) ||
           (ip[0] == 100 && (ip[1] & 0xC0) == 64);
}

/* The address alone: "a.b.c.d" or IPv6's text (RFC 5952: lowercase, the longest run of two or more zero groups as
   "::"). */
static inline void na_host_text(const PlatAddr *a, char *out, size_t cap) {
    if (!cap) return;
    if (!a->v6) {
        snprintf(out, cap, "%u.%u.%u.%u", a->ip[0], a->ip[1], a->ip[2], a->ip[3]);
        return;
    }
    {
        unsigned g[8];
        int k, best = -1, best_n = 0, run = -1, run_n = 0;
        size_t n = 0;
        for (k = 0; k < 8; k++) g[k] = (unsigned)a->ip[2 * k] << 8 | a->ip[2 * k + 1];
        for (k = 0; k <= 8; k++) {
            if (k < 8 && g[k] == 0) {
                if (run < 0) run = k, run_n = 0;
                run_n++;
            } else if (run >= 0) {
                if (run_n > best_n) best = run, best_n = run_n;
                run = -1;
            }
        }
        if (best_n < 2) best = -1;
        out[0] = 0;
        for (k = 0; k < 8 && n + 6 < cap; k++) {
            if (k == best) {
                n += (size_t)snprintf(out + n, cap - n, "::");
                k += best_n - 1;
                continue;
            }
            n += (size_t)snprintf(out + n, cap - n, "%x%s", g[k], k < 7 && k + 1 != best ? ":" : "");
        }
    }
}

/* The address and its port: "a.b.c.d:port", "[x:y::z]:port". */
static inline void na_text(const PlatAddr *a, char *out, size_t cap) {
    char h[48];
    na_host_text(a, h, sizeof(h));
    snprintf(out, cap, a->v6 ? "[%s]:%u" : "%s:%u", h, a->port);
}

/* An address without its port: "a.b.c.d" or IPv6's text (with "::"; no IPv4 tail, no scope); 1 read. The port is left
   as it was. */
static inline int na_host_parse(const char *s, PlatAddr *a) {
    unsigned v[4];
    char tail;
    int k;
    if (sscanf(s, "%3u.%3u.%3u.%3u%c", &v[0], &v[1], &v[2], &v[3], &tail) == 4) {
        if (v[0] > 255 || v[1] > 255 || v[2] > 255 || v[3] > 255) return 0;
        memset(a->ip, 0, sizeof(a->ip));
        for (k = 0; k < 4; k++) a->ip[k] = (unsigned char)v[k];
        a->v6 = 0;
        a->scope = 0;
        return 1;
    }
    {
        unsigned g[8], after[8];
        int n = 0, m = 0, dbl = 0, digits = 0;
        unsigned cur = 0;
        const char *p = s;
        if (!*p) return 0;
        if (p[0] == ':' && p[1] == ':') dbl = 1, p += 2;
        else if (p[0] == ':') return 0;
        while (*p) {
            int c = *p, x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (x >= 0) {
                if (++digits > 4) return 0;
                cur = cur << 4 | (unsigned)x;
                p++;
                if (*p) continue;
            } else if (c != ':') {
                return 0;
            }
            if (!digits) return 0;
            if (dbl) {
                if (m >= 8) return 0;
                after[m++] = cur;
            } else {
                if (n >= 8) return 0;
                g[n++] = cur;
            }
            cur = 0;
            digits = 0;
            if (!*p) break;
            p++; /* the ':' */
            if (*p == ':') {
                if (dbl) return 0;
                dbl = 1;
                p++;
                if (!*p) break;
            } else if (!*p) {
                return 0;
            }
        }
        if (dbl ? n + m > 7 : n != 8) return 0;
        for (k = n; k < 8 - m; k++) g[k] = 0;
        for (k = 0; k < m; k++) g[8 - m + k] = after[k];
        for (k = 0; k < 8; k++) a->ip[2 * k] = (unsigned char)(g[k] >> 8), a->ip[2 * k + 1] = (unsigned char)g[k];
        a->v6 = 1;
        a->scope = 0;
        return 1;
    }
}

/* "a.b.c.d:port" or "[IPv6]:port" (the caches' and the test words' form); 1 read, port 1..65535. */
static inline int na_parse(const char *s, PlatAddr *a) {
    char h[64];
    const char *c;
    unsigned port;
    char tail;
    size_t l;
    if (s[0] == '[') {
        c = strchr(s, ']');
        if (!c || c[1] != ':') return 0;
        l = (size_t)(c - s - 1);
        c++;
        s++;
    } else {
        c = strrchr(s, ':');
        if (!c) return 0;
        l = (size_t)(c - s);
    }
    if (l >= sizeof(h) || sscanf(c + 1, "%5u%c", &port, &tail) != 1 || port < 1 || port > 65535) return 0;
    memcpy(h, s, l);
    h[l] = 0;
    if (!na_host_parse(h, a)) return 0;
    a->port = (unsigned short)port;
    return 1;
}

/* IPv4's or IPv6's loopback (a test run's). */
static inline void na_set_loopback(PlatAddr *a, int v6) {
    memset(a, 0, sizeof(*a));
    a->v6 = (unsigned char)(v6 != 0);
    if (v6) a->ip[15] = 1;
    else a->ip[0] = 127, a->ip[3] = 1;
}
