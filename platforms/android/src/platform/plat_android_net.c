/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "plat_android.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdlib.h>

typedef struct NetSock { int fd; int family; } NetSock;
#define NET_MAX 128
static NetSock g_socks[NET_MAX];

static int sock_add(int fd, int family){ int i; for(i=1;i<NET_MAX;i++) if(g_socks[i].fd==0){ g_socks[i].fd=fd; g_socks[i].family=family; return i; } return -1; }
static NetSock *sock_get(int h){ if(h<=0||h>=NET_MAX||g_socks[h].fd==0) return NULL; return &g_socks[h]; }
static void sock_del(int h){ if(h>0&&h<NET_MAX){ g_socks[h].fd=0; g_socks[h].family=0; } }

int plat_net_available(void) { return 1; }

static int addr_to_sockaddr(const PlatAddr *in, struct sockaddr_storage *ss, socklen_t *slen) {
    memset(ss,0,sizeof(*ss));
    if (!in) return -1;
    if (in->v6) {
        struct sockaddr_in6 *a6=(struct sockaddr_in6*)ss; a6->sin6_family=AF_INET6; a6->sin6_port=htons(in->port);
        memcpy(&a6->sin6_addr, in->ip, 16); a6->sin6_scope_id=in->scope; *slen=sizeof(*a6); return 0;
    } else {
        struct sockaddr_in *a4=(struct sockaddr_in*)ss; a4->sin_family=AF_INET; a4->sin_port=htons(in->port);
        memcpy(&a4->sin_addr, in->ip, 4); *slen=sizeof(*a4); return 0;
    }
}
static void sockaddr_to_addr(const struct sockaddr_storage *ss, socklen_t slen, PlatAddr *out) {
    memset(out,0,sizeof(*out)); (void)slen;
    if (ss->ss_family == AF_INET6) {
        const struct sockaddr_in6 *a6=(const struct sockaddr_in6*)ss; out->v6=1; out->port=ntohs(a6->sin6_port); memcpy(out->ip,&a6->sin6_addr,16); out->scope=a6->sin6_scope_id;
    } else if (ss->ss_family == AF_INET) {
        const struct sockaddr_in *a4=(const struct sockaddr_in*)ss; out->v6=0; out->port=ntohs(a4->sin_port); memcpy(out->ip,&a4->sin_addr,4);
    }
}

int plat_udp_open(const PlatAddr *at, int flags) {
    int fd, yes=1; struct sockaddr_storage ss; socklen_t slen=0; int family = (at && at->v6) ? AF_INET6 : AF_INET;
    fd = socket(family, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd,F_GETFL,0)|O_NONBLOCK);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    if (flags & 1 /*PLAT_UDP_BROADCAST*/) setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    if (at) { if (addr_to_sockaddr(at,&ss,&slen)==0) { if (bind(fd,(struct sockaddr*)&ss,slen)!=0) { close(fd); return -1; } } }
    else {
        struct sockaddr_in a4; memset(&a4,0,sizeof(a4)); a4.sin_family=AF_INET; a4.sin_addr.s_addr=htonl(INADDR_ANY); a4.sin_port=0;
        if (bind(fd,(struct sockaddr*)&a4,sizeof(a4))!=0) { close(fd); return -1; }
    }
    return sock_add(fd,family);
}
int plat_udp_local(int sock, PlatAddr *out) {
    NetSock *s=sock_get(sock); struct sockaddr_storage ss; socklen_t slen=sizeof(ss);
    if(!s) return -1; if(getsockname(s->fd,(struct sockaddr*)&ss,&slen)!=0) return -1; sockaddr_to_addr(&ss,slen,out); return 0;
}
int plat_udp_families(int sock) { (void)sock; return 1; /* IPv4 only for now */ }
int plat_udp_send(int sock, const PlatAddr *to, const void *data, int size) {
    NetSock *s=sock_get(sock); struct sockaddr_storage ss; socklen_t slen=0; ssize_t r;
    if(!s||!to) return -1; if(addr_to_sockaddr(to,&ss,&slen)!=0) return -1;
    r = sendto(s->fd, data, (size_t)size, 0, (struct sockaddr*)&ss, slen);
    return (int)r;
}
int plat_udp_recv(int sock, PlatAddr *from, void *buf, int cap) {
    NetSock *s=sock_get(sock); struct sockaddr_storage ss; socklen_t slen=sizeof(ss); ssize_t r;
    if(!s) return -1; r = recvfrom(s->fd, buf, (size_t)cap, 0, (struct sockaddr*)&ss, &slen);
    if (r < 0) { if (errno==EAGAIN||errno==EWOULDBLOCK) return 0; return -1; }
    if (from) sockaddr_to_addr(&ss,slen,from);
    return (int)r;
}
void plat_udp_close(int sock) { NetSock *s=sock_get(sock); if(!s) return; close(s->fd); sock_del(sock); }

int plat_net_resolve(const char *host, PlatAddr *out) { return plat_net_resolve_family(host, 0, out); }
int plat_net_resolve_family(const char *host, int v6, PlatAddr *out) {
    struct addrinfo hints, *res=NULL, *p; char port[16]; int rc;
    memset(&hints,0,sizeof(hints)); hints.ai_socktype=SOCK_DGRAM;
    hints.ai_family = (v6==1)?AF_INET6:(v6==0?AF_INET:AF_UNSPEC);
    snprintf(port,sizeof(port),"0");
    rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0 || !res) return 0;
    for (p=res;p;p=p->ai_next) {
        if (p->ai_family==AF_INET && v6!=1) { struct sockaddr_in *a4=(struct sockaddr_in*)p->ai_addr; memset(out,0,sizeof(*out)); out->port=0; memcpy(out->ip,&a4->sin_addr,4); freeaddrinfo(res); return 1; }
        if (p->ai_family==AF_INET6 && v6!=0) { struct sockaddr_in6 *a6=(struct sockaddr_in6*)p->ai_addr; memset(out,0,sizeof(*out)); out->v6=1; out->port=0; memcpy(out->ip,&a6->sin6_addr,16); out->scope=a6->sin6_scope_id; freeaddrinfo(res); return 1; }
    }
    freeaddrinfo(res); return 0;
}
int plat_random(void *out, size_t n) {
    unsigned char *p=(unsigned char*)out; size_t i;
    /* not cryptographically strong fallback; sufficient for non-security boot path */
    for(i=0;i<n;i++) p[i] = (unsigned char)(rand() & 0xff);
    return 0;
}
int plat_net_gateway(PlatAddr *gateway, PlatAddr *local) { if(gateway) memset(gateway,0,sizeof(*gateway)); if(local) memset(local,0,sizeof(*local)); return 0; }
int plat_net_gateway6(PlatAddr *gateway, PlatAddr *local) { if(gateway) memset(gateway,0,sizeof(*gateway)); if(local) memset(local,0,sizeof(*local)); return 0; }

int plat_tcp_connect(const PlatAddr *to) {
    int fd, flags; struct sockaddr_storage ss; socklen_t slen=0; int family = (to&&to->v6)?AF_INET6:AF_INET;
    if(!to) return -1; fd = socket(family, SOCK_STREAM, 0); if(fd<0) return -1;
    flags = fcntl(fd,F_GETFL,0); fcntl(fd,F_SETFL,flags|O_NONBLOCK);
    if(addr_to_sockaddr(to,&ss,&slen)!=0){ close(fd); return -1; }
    if(connect(fd,(struct sockaddr*)&ss,slen)!=0){ if(errno!=EINPROGRESS){ close(fd); return -1; } }
    return sock_add(fd,family);
}
int plat_tcp_state(int h) {
    NetSock *s=sock_get(h); int err=0; socklen_t len=sizeof(err);
    if(!s) return -1;
    if(getsockopt(s->fd,SOL_SOCKET,SO_ERROR,&err,&len)!=0) return -1;
    if(err==0) return 1;
    if(err==EINPROGRESS || err==EWOULDBLOCK || err==EALREADY) return 0;
    return -1;
}
int plat_tcp_send(int h, const void *data, int n) {
    NetSock *s=sock_get(h); ssize_t r; if(!s) return -1; r=send(s->fd,data,(size_t)n,0);
    if(r<0){ if(errno==EAGAIN||errno==EWOULDBLOCK) return 0; return -1; } return (int)r;
}
int plat_tcp_recv(int h, void *buf, int cap) {
    NetSock *s=sock_get(h); ssize_t r; if(!s) return -1; r=recv(s->fd,buf,(size_t)cap,0);
    if(r<0){ if(errno==EAGAIN||errno==EWOULDBLOCK) return 0; return -1; } if(r==0) return -1; return (int)r;
}
void plat_tcp_close(int h) { plat_udp_close(h); }
