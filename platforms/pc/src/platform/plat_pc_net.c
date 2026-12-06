/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>

#include <stdlib.h>
#include <string.h>

/* The network on the PC (plat.h, "the network"): Winsock 2's UDP sockets, never blocking, for the multiplayer (net.c;
   docs/MULTIPLAYER.md). The common code knows only the handles below; nothing else of Winsock leaves this file.
   docs/PORTING_PC.md, "The network (multiplayer)".

   IPv6 (docs/MULTIPLAYER.md, "Step 4: IPv6"): a handle holds up to two sockets at the same port, an IPv4 one and an
   IPv6 one (IPV6_V6ONLY on: the IPv4 traffic has its own socket, so no peer is ever seen as an IPv4-mapped address and a
   test run binds 127.0.0.1 and ::1 side by side, which one dual-stack socket cannot); a datagram leaves by the socket of
   its destination's family, and both are read. A machine without IPv6 (none installed, no global address) keeps IPv4
   alone. */

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

#define NET_SOCKS 16
static struct {
    SOCKET s[2]; /* [0] IPv4, [1] IPv6, INVALID_SOCKET none */
    int used, next;
} g_udp[NET_SOCKS];
static int g_wsa; /* 1 started, -1 failed */

static int wsa_up(void) {
    WSADATA d;
    if (g_wsa == 0) g_wsa = WSAStartup(MAKEWORD(2, 2), &d) == 0 ? 1 : -1;
    return g_wsa > 0;
}

int plat_net_available(void) {
    return wsa_up();
}

static int to_sa(const PlatAddr *a, struct sockaddr_storage *ss) {
    memset(ss, 0, sizeof(*ss));
    if (a->v6) {
        struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)ss;
        s6->sin6_family = AF_INET6;
        s6->sin6_port = htons(a->port);
        memcpy(&s6->sin6_addr, a->ip, 16);
        s6->sin6_scope_id = a->scope;
        return (int)sizeof(*s6);
    } else {
        struct sockaddr_in *s4 = (struct sockaddr_in *)ss;
        s4->sin_family = AF_INET;
        s4->sin_port = htons(a->port);
        memcpy(&s4->sin_addr.s_addr, a->ip, 4);
        return (int)sizeof(*s4);
    }
}

static void from_sa(const struct sockaddr_storage *ss, PlatAddr *a) {
    memset(a, 0, sizeof(*a));
    if (ss->ss_family == AF_INET6) {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)ss;
        static const unsigned char mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
        a->port = ntohs(s6->sin6_port);
        if (memcmp(&s6->sin6_addr, mapped, 12) == 0) {
            /* (an IPv4 peer through a dual-stack socket: never ours, said as IPv4 all the same) */
            memcpy(a->ip, (const unsigned char *)&s6->sin6_addr + 12, 4);
            return;
        }
        memcpy(a->ip, &s6->sin6_addr, 16);
        a->v6 = 1;
        a->scope = s6->sin6_scope_id;
    } else {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)ss;
        memcpy(a->ip, &s4->sin_addr.s_addr, 4);
        a->port = ntohs(s4->sin_port);
    }
}

/* One socket of a family bound to *at (its own family), never blocking; INVALID_SOCKET when it cannot be. */
static SOCKET udp_one(const PlatAddr *at, int broadcast) {
    struct sockaddr_storage ss;
    u_long nb = 1;
    BOOL off = FALSE, on = TRUE;
    DWORD got = 0;
    int len;
    SOCKET s = socket(at->v6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    /* A datagram refused by the other machine (an ICMP "port unreachable") would make the next recvfrom fail with
       WSAECONNRESET on Windows: not for a socket that serves many peers. */
    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), 0, 0, &got, 0, 0);
    if (broadcast && !at->v6) setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof(on));
    if (at->v6) setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&on, sizeof(on));
    /* No other program may take the same port (two servers on one machine take successive ports, net.c). */
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&on, sizeof(on));
    /* Room for a frame's datagrams of the downloads' flow (docs/MULTIPLAYER.md, "The downloads' speed"): the receiver's
       ring of segments (NET_FLOW_RING x 1.2 KB) can arrive between two frames, the sender's burst of a frame leaves at
       once; Windows' 64 KiB would drop them (8 MiB: a frame of the menus without the focus, 26 ms, at 300 MB/s). */
    {
        int rcv = 8 << 20, snd = 2 << 20;
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&rcv, sizeof(rcv));
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char *)&snd, sizeof(snd));
    }
    len = to_sa(at, &ss);
    if (bind(s, (struct sockaddr *)&ss, len) != 0 || ioctlsocket(s, FIONBIO, &nb) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static unsigned short sock_port(SOCKET s) {
    struct sockaddr_storage ss;
    int len = sizeof(ss);
    PlatAddr a;
    if (getsockname(s, (struct sockaddr *)&ss, &len) != 0) return 0;
    from_sa(&ss, &a);
    return a.port;
}

/* The other family's address that goes with *at for PLAT_UDP_BOTH: any with any, the loopback with the loopback; 0 none. */
static int other_family(const PlatAddr *at, PlatAddr *o) {
    int k, zero = 1;
    memset(o, 0, sizeof(*o));
    o->port = at->port;
    o->v6 = (unsigned char)!at->v6;
    for (k = 0; k < (at->v6 ? 16 : 4); k++) zero &= at->ip[k] == 0;
    if (zero) return 1;
    if (!at->v6 && at->ip[0] == 127) {
        o->ip[15] = 1;
        return 1;
    }
    if (at->v6) {
        for (k = 0; k < 15 && at->ip[k] == 0; k++) {
        }
        if (k == 15 && at->ip[15] == 1) {
            o->ip[0] = 127, o->ip[3] = 1;
            return 1;
        }
    }
    return 0;
}

/* The system has that family's sockets (IPv6 can be removed from Windows); asked once. */
static int family_ok(int v6) {
    static int known[2];
    if (!known[v6]) {
        SOCKET s = socket(v6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        known[v6] = s == INVALID_SOCKET ? -1 : 1;
        if (s != INVALID_SOCKET) closesocket(s);
    }
    return known[v6] > 0;
}

int plat_udp_open(const PlatAddr *at, int flags) {
    PlatAddr o;
    int i, tries, both;
    if (!at || !wsa_up()) return -1;
    for (i = 0; i < NET_SOCKS && g_udp[i].used; i++) {
    }
    if (i == NET_SOCKS) return -1;
    g_udp[i].s[0] = g_udp[i].s[1] = INVALID_SOCKET;
    both = (flags & PLAT_UDP_BOTH) && other_family(at, &o) && family_ok(o.v6);
    /* a free port (0): the first family's port given by the system, the other's asked at the same number, again with
       another when it is taken there (8 times; then the first family alone) */
    for (tries = 0; tries < 8; tries++) {
        SOCKET a = udp_one(at, flags & PLAT_UDP_BROADCAST), b = INVALID_SOCKET;
        if (a == INVALID_SOCKET) return -1;
        if (both) {
            o.port = at->port ? at->port : sock_port(a);
            b = udp_one(&o, flags & PLAT_UDP_BROADCAST);
            if (b == INVALID_SOCKET && !at->port && tries < 7) {
                closesocket(a);
                continue;
            }
        }
        g_udp[i].s[at->v6 ? 1 : 0] = a;
        g_udp[i].s[at->v6 ? 0 : 1] = b;
        break;
    }
    if (g_udp[i].s[0] == INVALID_SOCKET && g_udp[i].s[1] == INVALID_SOCKET) return -1;
    g_udp[i].used = 1;
    g_udp[i].next = 0;
    return i;
}

static int handle_ok(int h) {
    return h >= 0 && h < NET_SOCKS && g_udp[h].used;
}

int plat_udp_local(int sock, PlatAddr *out) {
    struct sockaddr_storage ss;
    int len = sizeof(ss), f;
    if (!handle_ok(sock) || !out) return -1;
    f = g_udp[sock].s[0] != INVALID_SOCKET ? 0 : 1;
    if (getsockname(g_udp[sock].s[f], (struct sockaddr *)&ss, &len) != 0) return -1;
    from_sa(&ss, out);
    return 0;
}

int plat_udp_families(int sock) {
    if (!handle_ok(sock)) return 0;
    return (g_udp[sock].s[0] != INVALID_SOCKET ? 1 : 0) | (g_udp[sock].s[1] != INVALID_SOCKET ? 2 : 0);
}

int plat_udp_send(int sock, const PlatAddr *to, const void *data, int size) {
    struct sockaddr_storage ss;
    SOCKET s;
    int r, len;
    if (!handle_ok(sock) || !to || !data || size < 0 || size > 1400) return -1;
    s = g_udp[sock].s[to->v6 ? 1 : 0];
    if (s == INVALID_SOCKET) return -1;
    len = to_sa(to, &ss);
    r = sendto(s, (const char *)data, size, 0, (struct sockaddr *)&ss, len);
    return r == SOCKET_ERROR ? -1 : r;
}

/* One family's next datagram: > 0 its size, 0 none, -2 cut, -1 failed. */
static int recv_one(SOCKET s, PlatAddr *from, void *buf, int cap) {
    struct sockaddr_storage ss;
    int len, r, e;
    for (;;) {
        len = sizeof(ss);
        r = recvfrom(s, (char *)buf, cap, 0, (struct sockaddr *)&ss, &len);
        if (r != SOCKET_ERROR) break;
        e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK) return 0;
        if (e == WSAEMSGSIZE) return -2;
        /* A refused datagram of before (WSAECONNRESET, should SIO_UDP_CONNRESET not be there): the next one. */
        if (e == WSAECONNRESET || e == WSAENETRESET) continue;
        return -1;
    }
    if (from) from_sa(&ss, from);
    return r;
}

int plat_udp_recv(int sock, PlatAddr *from, void *buf, int cap) {
    int k, r = 0;
    if (!handle_ok(sock) || !buf || cap <= 0) return -1;
    /* both families in turn (one waiting datagram of each a call at most: neither starves the other) */
    for (k = 0; k < 2; k++) {
        int f = (g_udp[sock].next + k) & 1;
        if (g_udp[sock].s[f] == INVALID_SOCKET) continue;
        r = recv_one(g_udp[sock].s[f], from, buf, cap);
        if (r != 0) {
            g_udp[sock].next = f ^ 1;
            return r;
        }
    }
    return 0;
}

void plat_udp_close(int sock) {
    int f;
    if (!handle_ok(sock)) return;
    for (f = 0; f < 2; f++) {
        if (g_udp[sock].s[f] != INVALID_SOCKET) closesocket(g_udp[sock].s[f]);
        g_udp[sock].s[f] = INVALID_SOCKET;
    }
    g_udp[sock].used = 0;
}

int plat_net_resolve_family(const char *host, int v6, PlatAddr *out) {
    struct addrinfo hints, *res = 0, *r;
    const struct addrinfo *pick = 0;
    if (!host || !host[0] || !out || !wsa_up()) return 0;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = v6 == 0 ? AF_INET : v6 == 1 ? AF_INET6 : AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    /* A numeric address is read without asking any name server. */
    hints.ai_flags = AI_NUMERICHOST;
    if (getaddrinfo(host, 0, &hints, &res) != 0) {
        hints.ai_flags = 0;
        res = 0;
        if (getaddrinfo(host, 0, &hints, &res) != 0) res = 0;
    }
    /* either: IPv4 first */
    for (r = res; r && !pick; r = r->ai_next) {
        if (r->ai_family == AF_INET && r->ai_addrlen >= (int)sizeof(struct sockaddr_in)) pick = r;
    }
    for (r = res; r && !pick; r = r->ai_next) {
        if (r->ai_family == AF_INET6 && r->ai_addrlen >= (int)sizeof(struct sockaddr_in6)) pick = r;
    }
    if (pick) {
        struct sockaddr_storage ss;
        unsigned short port = out->port;
        memset(&ss, 0, sizeof(ss));
        memcpy(&ss, pick->ai_addr, pick->ai_addrlen < sizeof(ss) ? pick->ai_addrlen : sizeof(ss));
        from_sa(&ss, out);
        out->port = port;
    }
    if (res) freeaddrinfo(res);
    return pick != 0;
}

int plat_net_resolve(const char *host, PlatAddr *out) {
    return plat_net_resolve_family(host, 2, out);
}

int plat_random(void *out, size_t n) {
    if (!out) return 0;
    return BCryptGenRandom(0, (PUCHAR)out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

/* The default gateway: the routing table's best route to a public address (GetBestRoute reads the table; nothing is
   sent), its next hop; this machine's address on that route: a UDP socket "connected" towards the gateway (no datagram
   leaves: connect only binds the route) and its own address read back. */
int plat_net_gateway(PlatAddr *gateway, PlatAddr *local) {
    MIB_IPFORWARDROW row;
    struct sockaddr_in sin, me;
    int len = sizeof(me);
    SOCKET s;
    DWORD dest;
    if (!gateway || !local || !wsa_up()) return 0;
    memset(&row, 0, sizeof(row));
    dest = htonl(0x08080808u); /* any public address: only the route to it is read */
    if (GetBestRoute(dest, 0, &row) != NO_ERROR || row.dwForwardNextHop == 0) return 0;
    memset(gateway, 0, sizeof(*gateway));
    memcpy(gateway->ip, &row.dwForwardNextHop, 4);
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(1900);
    memcpy(&sin.sin_addr.s_addr, gateway->ip, 4);
    if (connect(s, (struct sockaddr *)&sin, sizeof(sin)) != 0 || getsockname(s, (struct sockaddr *)&me, &len) != 0) {
        closesocket(s);
        return 0;
    }
    closesocket(s);
    memset(local, 0, sizeof(*local));
    memcpy(local->ip, &me.sin_addr.s_addr, 4);
    return 1;
}

/* IPv6's: this machine's global address the Internet's traffic leaves from (a UDP socket "connected" towards a public
   IPv6 address: no datagram leaves, the system only picks the route and the source), then the adapter that holds it and
   its default gateway (GetAdaptersAddresses, the system's tables; usually a link-local address, its scope the
   adapter's). */
int plat_net_gateway6(PlatAddr *gateway, PlatAddr *local) {
    static const unsigned char probe[16] = {0x20, 0x01, 0x48, 0x60, 0x48, 0x60, 0, 0, 0, 0, 0, 0, 0, 0, 0x88, 0x88};
    struct sockaddr_in6 to, me;
    int len = sizeof(me), found = 0;
    SOCKET s;
    ULONG size = 16384;
    IP_ADAPTER_ADDRESSES *aa, *a;
    if (!gateway || !local || !wsa_up()) return 0;
    s = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    memset(&to, 0, sizeof(to));
    to.sin6_family = AF_INET6;
    to.sin6_port = htons(53);
    memcpy(&to.sin6_addr, probe, 16);
    if (connect(s, (struct sockaddr *)&to, sizeof(to)) != 0 || getsockname(s, (struct sockaddr *)&me, &len) != 0) {
        closesocket(s);
        return 0;
    }
    closesocket(s);
    /* a global address only (2000::/3) */
    if ((((const unsigned char *)&me.sin6_addr)[0] & 0xE0) != 0x20) return 0;
    memset(local, 0, sizeof(*local));
    memcpy(local->ip, &me.sin6_addr, 16);
    local->v6 = 1;
    memset(gateway, 0, sizeof(*gateway));
    aa = (IP_ADAPTER_ADDRESSES *)malloc(size);
    if (!aa) return 1;
    if (GetAdaptersAddresses(AF_INET6, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_MULTICAST, 0, aa, &size) ==
        ERROR_BUFFER_OVERFLOW) {
        free(aa);
        aa = size < (1u << 20) ? (IP_ADAPTER_ADDRESSES *)malloc(size) : 0;
        if (!aa || GetAdaptersAddresses(AF_INET6, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_MULTICAST, 0, aa, &size) !=
                       NO_ERROR) {
            free(aa);
            return 1;
        }
    }
    for (a = aa; a && !found; a = a->Next) {
        IP_ADAPTER_UNICAST_ADDRESS *u;
        int mine = 0;
        for (u = a->FirstUnicastAddress; u && !mine; u = u->Next) {
            const struct sockaddr_in6 *x = (const struct sockaddr_in6 *)u->Address.lpSockaddr;
            mine = x && x->sin6_family == AF_INET6 && memcmp(&x->sin6_addr, &me.sin6_addr, 16) == 0;
        }
        if (!mine || !a->FirstGatewayAddress || !a->FirstGatewayAddress->Address.lpSockaddr) continue;
        {
            const struct sockaddr_in6 *g = (const struct sockaddr_in6 *)a->FirstGatewayAddress->Address.lpSockaddr;
            if (g->sin6_family != AF_INET6) continue;
            memset(gateway, 0, sizeof(*gateway));
            memcpy(gateway->ip, &g->sin6_addr, 16);
            gateway->v6 = 1;
            gateway->scope = g->sin6_scope_id ? g->sin6_scope_id : a->Ipv6IfIndex;
            found = 1;
        }
    }
    free(aa);
    (void)found;
    return 1;
}

/* TCP, never blocking (the router's UPnP over HTTP): a few connections at once. */
#define TCP_SOCKS 4
static SOCKET g_tcp[TCP_SOCKS];
static int g_tcp_used[TCP_SOCKS];

static SOCKET tcp_of(int h) {
    return h >= 0 && h < TCP_SOCKS && g_tcp_used[h] ? g_tcp[h] : INVALID_SOCKET;
}

int plat_tcp_connect(const PlatAddr *to) {
    struct sockaddr_storage ss;
    u_long nb = 1;
    SOCKET s;
    int i, r, len;
    if (!to || !wsa_up()) return -1;
    for (i = 0; i < TCP_SOCKS && g_tcp_used[i]; i++) {
    }
    if (i == TCP_SOCKS) return -1;
    s = socket(to->v6 ? AF_INET6 : AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return -1;
    if (ioctlsocket(s, FIONBIO, &nb) != 0) {
        closesocket(s);
        return -1;
    }
    len = to_sa(to, &ss);
    r = connect(s, (struct sockaddr *)&ss, len);
    if (r != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(s);
        return -1;
    }
    g_tcp[i] = s;
    g_tcp_used[i] = 1;
    return i;
}

int plat_tcp_state(int h) {
    SOCKET s = tcp_of(h);
    fd_set w, e;
    struct timeval tv = {0, 0};
    if (s == INVALID_SOCKET) return -1;
    FD_ZERO(&w);
    FD_ZERO(&e);
    FD_SET(s, &w);
    FD_SET(s, &e);
    if (select(0, 0, &w, &e, &tv) == SOCKET_ERROR) return -1;
    if (FD_ISSET(s, &e)) return -1;
    return FD_ISSET(s, &w) ? 1 : 0;
}

int plat_tcp_send(int h, const void *data, int n) {
    SOCKET s = tcp_of(h);
    int r;
    if (s == INVALID_SOCKET || !data || n < 0) return -1;
    r = send(s, (const char *)data, n, 0);
    if (r == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
    return r;
}

int plat_tcp_recv(int h, void *buf, int cap) {
    SOCKET s = tcp_of(h);
    int r;
    if (s == INVALID_SOCKET || !buf || cap <= 0) return -1;
    r = recv(s, (char *)buf, cap, 0);
    if (r == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
    return r == 0 ? -1 : r;
}

void plat_tcp_close(int h) {
    SOCKET s = tcp_of(h);
    if (s == INVALID_SOCKET) return;
    closesocket(s);
    g_tcp_used[h] = 0;
}
