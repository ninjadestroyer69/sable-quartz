/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netgate.h"

#include "common.h"
#include "netaddr.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The player's router (netgate.h). PCP and NAT-PMP are asked at once (one datagram each on the gateway's port 5351, a
   NAT-PMP router answering a PCP request with its own version, RFC 6887 section 9), and UPnP IGD beside them (SSDP's
   M-SEARCH sent to the gateway itself on port 1900, its device's description over HTTP, then SOAP); the first that has
   both ports open wins. A lease of an hour, renewed every half hour while the server runs; given back at its end.

   The public port (1 December 2026, the rest of step 4): a router may give another public port than the one asked (a box
   whose public address is shared between customers forwards only a range of ports; a NAT on the loopback cannot give the
   same number). Each protocol says which: PCP and NAT-PMP answer with the public port (a PCP router that has no room for
   the port suggested, NO_RESOURCES or CANNOT_PROVIDE_EXTERNAL, is asked again with no preference, RFC 6887 11.1); UPnP
   IGD v2 has AddAnyPortMapping, asked when AddPortMapping is refused, which answers with the port it reserved; for an
   AddPortMapping that succeeded, the router's own table is read back (GetSpecificPortMappingEntry) and a mapping that is
   not there for this machine's port is not used ("the router answered ... but"). The ports used are the ones the router
   names; net.c's hosting test then probes them from another node, and only then are they announced. A SOAP fault's
   description is logged with its code. */

#define RESP_MAX 65536
#define LEASE 3600
#define TOTAL_TIME 12.0

static const char k_ssdp_st[] = "urn:schemas-upnp-org:device:InternetGatewayDevice:1";
static const char *const k_services[] = {"urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANIPConnection:1",
                                         "urn:schemas-upnp-org:service:WANPPPConnection:1"};
static const char *const k_services6[] = {"urn:schemas-upnp-org:service:WANIPv6FirewallControl:1"};

enum { UP_IDLE, UP_SSDP, UP_DESC, UP_SOAP, UP_DONE, UP_FAIL };
enum { SOAP_ADD0, SOAP_ADD1, SOAP_ANY0, SOAP_ANY1, SOAP_CHK0, SOAP_CHK1, SOAP_EXT, SOAP_DEL0, SOAP_DEL1, SOAP_END };

static struct {
    int on, closing;
    NetGateLog log;
    NetGateResult r;
    PlatAddr gw, local;
    unsigned short port[2];
    int test;
    unsigned short ssdp_port, pmp_port;
    double t0, renew_t;
    /* PCP / NAT-PMP */
    int usock, pmp_v0, pmp_tries, pmp_ok[2], pmp_dead, pcp_nopref[2];
    double pmp_t;
    uint8_t nonce[2][12];
    /* UPnP */
    int up, ssock, ssdp_tries, soap, lease0, tcp, req_n, req_sent, resp_n;
    int v2;                   /* the service is WANIPConnection:2 (AddAnyPortMapping) */
    int undo;                 /* the mappings asked are given back, then UPnP has failed (a table that does not hold them) */
    unsigned short up_ext[2]; /* the public ports UPnP asked for, then the ones it reserved */
    double up_t;
    char loc_path[256], control[256], service[96];
    unsigned short http_port;
    char req[2048];
    uint8_t resp[RESP_MAX + 1];
    uint8_t scratch[RESP_MAX + 1];
    /* IPv6's pinholes: PCP over IPv6 (its socket, tries, nonces, the ports it opened), UPnP's WANIPv6FirewallControl (its
       control URL, its step: 0 none, 1 asked, 2 done; the pinholes' identifiers for their DeletePinhole) */
    int v6, sock6, p6_tries, p6_ok[2], p6_dead, up6, up6_k;
    double p6_t;
    uint8_t nonce6[2][12];
    char control6[256];
    unsigned pin_id[2];
    int pin_ok[2], pin_closing;
} G = {.usock = -1, .ssock = -1, .tcp = -1, .sock6 = -1};

static void say(const char *fmt, ...) {
    char line[400];
    va_list ap;
    if (!G.log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    G.log(line);
}

static void ip_text(const unsigned char ip[4], char *out, size_t cap) {
    snprintf(out, cap, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

static int private_ip(const unsigned char ip[4]) {
    return ip[0] == 10 || (ip[0] == 172 && (ip[1] & 0xF0) == 16) || (ip[0] == 192 && ip[1] == 168) || (ip[0] == 100 && (ip[1] & 0xC0) == 64) ||
           ip[0] == 127 || ip[0] == 0;
}

static uint16_t be16(const uint8_t *p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void put16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* ---- the readers ---- */

/* A header's value of an HTTP-like text (SSDP, HTTP): case-insensitive name at a line's start; 1 found. */
static int header_value(const char *t, int n, const char *name, char *out, size_t cap) {
    int i = 0;
    size_t nl = strlen(name);
    while (i < n) {
        int e = i;
        while (e < n && t[e] != '\n') e++;
        if ((size_t)(e - i) > nl && strncasecmp(t + i, name, nl) == 0 && t[i + (int)nl] == ':') {
            int s = i + (int)nl + 1, k = 0;
            while (s < e && (t[s] == ' ' || t[s] == '\t')) s++;
            while (s < e && t[s] != '\r' && (size_t)k + 1 < cap) out[k++] = t[s++];
            out[k] = 0;
            return 1;
        }
        i = e + 1;
    }
    return 0;
}

/* "http://a.b.c.d:port/path" on the gateway's address (a name or another address refused). */
static int url_split(const char *url, const unsigned char gw[4], unsigned short *port, char *path, size_t cap) {
    unsigned v[4], p = 80;
    int used = 0, i;
    const char *s;
    if (strncasecmp(url, "http://", 7) != 0) return 0;
    if (sscanf(url + 7, "%3u.%3u.%3u.%3u%n", &v[0], &v[1], &v[2], &v[3], &used) != 4) return 0;
    for (i = 0; i < 4; i++) {
        if (v[i] != gw[i]) return 0;
    }
    s = url + 7 + used;
    if (*s == ':') {
        int u2 = 0;
        if (sscanf(s + 1, "%5u%n", &p, &u2) != 1 || p < 1 || p > 65535) return 0;
        s += 1 + u2;
    }
    if (*s != '/' || strlen(s) >= cap) return 0;
    for (i = 0; s[i]; i++) {
        if ((unsigned char)s[i] <= 32 || (unsigned char)s[i] >= 127 || s[i] == '"' || s[i] == '<' || s[i] == '>') return 0;
    }
    *port = (unsigned short)p;
    memcpy(path, s, strlen(s) + 1);
    return 1;
}

int netgate_parse_ssdp(const uint8_t *d, int n, const unsigned char gw[4], char *location, size_t cap) {
    char loc[300], path[256];
    unsigned short port;
    if (!d || n <= 12 || n > 2048 || strncmp((const char *)d, "HTTP/1.", 7) != 0) return 0;
    if (!memchr(d, '\n', (size_t)n)) return 0;
    if (strncmp((const char *)d + 9, "200", 3) != 0) return 0;
    if (!header_value((const char *)d, n, "LOCATION", loc, sizeof(loc))) return 0;
    if (!url_split(loc, gw, &port, path, sizeof(path))) return 0;
    if (location && cap) str_copy(location, cap, loc);
    return 1;
}

/* An HTTP answer: its status, its body (chunked bodies put together in scratch). */
int netgate_parse_http(const uint8_t *d, int n, int *status, const uint8_t **body, int *body_len, uint8_t *scratch, int scratch_cap) {
    const char *t = (const char *)d;
    char v[64];
    int i, hend = -1, st;
    if (!d || n < 12 || n > RESP_MAX || strncmp(t, "HTTP/1.", 7) != 0 || t[8] != ' ') return 0;
    if (!isdigit((unsigned char)t[9]) || !isdigit((unsigned char)t[10]) || !isdigit((unsigned char)t[11])) return 0;
    st = (t[9] - '0') * 100 + (t[10] - '0') * 10 + (t[11] - '0');
    for (i = 0; i + 3 < n; i++) {
        if (t[i] == '\r' && t[i + 1] == '\n' && t[i + 2] == '\r' && t[i + 3] == '\n') {
            hend = i + 4;
            break;
        }
    }
    if (hend < 0) return 0;
    *status = st;
    if (header_value(t, hend, "Transfer-Encoding", v, sizeof(v)) && strncasecmp(v, "chunked", 7) == 0) {
        int at = hend, out = 0;
        for (;;) {
            unsigned long len = 0;
            int digits = 0;
            while (at < n && isxdigit((unsigned char)t[at])) {
                if (++digits > 6) return 0;
                len = len * 16 + (unsigned long)(isdigit((unsigned char)t[at]) ? t[at] - '0' : (tolower((unsigned char)t[at]) - 'a' + 10));
                at++;
            }
            if (!digits) return 0;
            while (at < n && t[at] != '\n') at++;
            if (at >= n) return 0;
            at++;
            if (len == 0) break;
            if ((long)len > n - at || out + (int)len > scratch_cap) return 0;
            memcpy(scratch + out, d + at, len);
            out += (int)len;
            at += (int)len;
            if (at + 1 < n && t[at] == '\r' && t[at + 1] == '\n') at += 2;
        }
        *body = scratch;
        *body_len = out;
        return 1;
    }
    if (header_value(t, hend, "Content-Length", v, sizeof(v))) {
        long cl = strtol(v, 0, 10);
        if (cl < 0 || cl > n - hend) return 0;
        *body = d + hend;
        *body_len = (int)cl;
        return 1;
    }
    *body = d + hend;
    *body_len = n - hend;
    return 1;
}

/* The text between <tag> and </tag> (any namespace prefix), from *at on, before limit; 1 found, *at after it. */
static int xml_tag(const char *x, int limit, int *at, const char *tag, char *out, size_t cap) {
    size_t tl = strlen(tag);
    int i;
    for (i = *at; i + (int)tl + 2 < limit; i++) {
        int s, e, k = 0;
        if (x[i] != '<' || x[i + 1] == '/') continue;
        s = i + 1;
        while (s < limit && x[s] != '>' && x[s] != ':' && x[s] != ' ') s++;
        if (s < limit && x[s] == ':') s++;
        else s = i + 1;
        if (s + (int)tl >= limit || strncasecmp(x + s, tag, tl) != 0 || (x[s + tl] != '>' && x[s + tl] != ' ')) continue;
        while (s < limit && x[s] != '>') s++;
        if (s >= limit) return 0;
        s++;
        e = s;
        while (e < limit && x[e] != '<') e++;
        if (e >= limit) return 0;
        while (s < e && isspace((unsigned char)x[s])) s++;
        while (e > s && isspace((unsigned char)x[e - 1])) e--;
        if ((size_t)(e - s) >= cap) return 0;
        for (; s < e; s++) {
            if ((unsigned char)x[s] < 32 || (unsigned char)x[s] >= 127) return 0;
            out[k++] = x[s];
        }
        out[k] = 0;
        *at = e;
        return 1;
    }
    return 0;
}

static int parse_desc_list(const char *xml, int n, const unsigned char gw[4], int gw_port, const char *const *list, int list_n, char *control, size_t ccap,
                           char *service, size_t scap) {
    int pref, at, services = 0;
    char base[256] = "";
    if (!xml || n <= 0 || n > RESP_MAX) return 0;
    at = 0;
    xml_tag(xml, n, &at, "URLBase", base, sizeof(base));
    for (pref = 0; pref < list_n; pref++) {
        at = 0;
        services = 0;
        for (;;) {
            char type[128], url[256], path[256];
            unsigned short port;
            int next;
            if (++services > 64 || !xml_tag(xml, n, &at, "serviceType", type, sizeof(type))) break;
            if (strcasecmp(type, list[pref]) != 0) continue;
            next = at;
            {
                /* its own service's controlURL: before the service's end, never a later one's */
                int end = at;
                while (end + 10 < n && strncasecmp(xml + end, "</service>", 10) != 0 && strncasecmp(xml + end, ":service>", 9) != 0) end++;
                if (!xml_tag(xml, end + 10 < n ? end : n, &next, "controlURL", url, sizeof(url))) continue;
            }
            if (url[0] == '/') {
                char abs[300], b2[260];
                unsigned short bp = (unsigned short)gw_port;
                char bpath[256];
                /* URLBase's host and port (its path, often none, does not count) */
                snprintf(b2, sizeof(b2), "%s%s", base, base[0] && !strchr(base + 7, '/') ? "/" : "");
                if (base[0] && url_split(b2, gw, &bp, bpath, sizeof(bpath))) gw_port = bp;
                snprintf(abs, sizeof(abs), "http://%u.%u.%u.%u:%d%s", gw[0], gw[1], gw[2], gw[3], gw_port, url);
                if (!url_split(abs, gw, &port, path, sizeof(path))) continue;
                snprintf(control, ccap, "%s", abs);
            } else {
                if (!url_split(url, gw, &port, path, sizeof(path))) continue;
                snprintf(control, ccap, "%s", url);
            }
            if (service && scap) snprintf(service, scap, "%s", list[pref]);
            return 1;
        }
    }
    return 0;
}

int netgate_parse_description(const char *xml, int n, const unsigned char gw[4], int gw_port, char *control, size_t ccap, char *service, size_t scap) {
    return parse_desc_list(xml, n, gw, gw_port, k_services, (int)(sizeof(k_services) / sizeof(k_services[0])), control, ccap, service, scap);
}

int netgate_parse_description6(const char *xml, int n, const unsigned char gw[4], int gw_port, char *control, size_t ccap) {
    return parse_desc_list(xml, n, gw, gw_port, k_services6, 1, control, ccap, 0, 0);
}

int netgate_parse_soap_value(const char *xml, int n, const char *tag, char *out, size_t cap) {
    int at = 0;
    if (!xml || n <= 0 || n > RESP_MAX || !tag || !out || !cap) return 0;
    out[0] = 0;
    return xml_tag(xml, n, &at, tag, out, cap);
}

int netgate_parse_soap(const char *xml, int n, int *error_code, unsigned char external[4]) {
    char v[64];
    int at = 0;
    unsigned a[4];
    if (!xml || n <= 0 || n > RESP_MAX) return 0;
    *error_code = 0;
    if (xml_tag(xml, n, &at, "errorCode", v, sizeof(v))) {
        long c = strtol(v, 0, 10);
        *error_code = c > 0 && c < 100000 ? (int)c : 1;
        return 1;
    }
    at = 0;
    if (external && xml_tag(xml, n, &at, "NewExternalIPAddress", v, sizeof(v))) {
        char tail;
        if (sscanf(v, "%3u.%3u.%3u.%3u%c", &a[0], &a[1], &a[2], &a[3], &tail) == 4 && a[0] < 256 && a[1] < 256 && a[2] < 256 && a[3] < 256) {
            int i;
            for (i = 0; i < 4; i++) external[i] = (unsigned char)a[i];
        }
    }
    return 1;
}

int netgate_parse_natpmp(const uint8_t *d, int n, int *op, int *result, unsigned short *internal, unsigned short *external, uint32_t *lifetime,
                         unsigned char ext_ip[4]) {
    if (!d || n < 8 || d[0] != 0 || d[1] < 128) return 0;
    *op = d[1] - 128;
    *result = be16(d + 2);
    if (*op == 0) {
        if (n < 12) return 0;
        memcpy(ext_ip, d + 8, 4);
        return 1;
    }
    if (*op == 1 || *op == 2) {
        if (n < 16) return *result != 0;
        *internal = be16(d + 8);
        *external = be16(d + 10);
        *lifetime = be32(d + 12);
        return 1;
    }
    return *result != 0;
}

int netgate_parse_pcp(const uint8_t *d, int n, const uint8_t nonce[12], int *result, unsigned short *internal, unsigned short *external,
                      uint32_t *lifetime, unsigned char ext_ip[4], int *version) {
    static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (!d || n < 4) return 0;
    *version = d[0];
    if (d[0] == 0) {
        /* a NAT-PMP router's answer to the version it does not know */
        *result = n >= 4 ? be16(d + 2) : 1;
        return 1;
    }
    if (d[0] != 2 || n < 60 || d[1] != 0x81) return 0;
    *result = d[3];
    *lifetime = be32(d + 4);
    if (memcmp(d + 24, nonce, 12) != 0 || d[36] != 17) return 0;
    *internal = be16(d + 40);
    *external = be16(d + 42);
    if (memcmp(d + 44, mapped, 12) == 0) memcpy(ext_ip, d + 56, 4);
    else memset(ext_ip, 0, 4);
    return 1;
}

/* ---- PCP and NAT-PMP ---- */

static void pmp_send(int k, uint32_t life) {
    uint8_t b[60];
    PlatAddr to = G.gw;
    to.port = G.pmp_port;
    if (G.usock < 0) return;
    if (!G.pmp_v0) {
        memset(b, 0, sizeof(b));
        b[0] = 2;
        b[1] = 1; /* MAP */
        put32(b + 4, life);
        b[18] = b[19] = 0xFF;
        memcpy(b + 20, G.local.ip, 4);
        memcpy(b + 24, G.nonce[k], 12);
        b[36] = 17; /* UDP */
        put16(b + 40, G.port[k]);
        /* the suggested public port: the same number, or, once the router had no room for it, the one it gave (a
           renewal) or none (0: no preference, RFC 6887 11.1) */
        put16(b + 42, G.pcp_nopref[k] ? (G.pmp_ok[k] ? G.r.ext_port[k] : 0) : G.port[k]);
        b[54] = b[55] = 0xFF; /* the suggested external address: ::ffff:0.0.0.0, any */
        plat_udp_send(G.usock, &to, b, 60);
    } else {
        memset(b, 0, 12);
        b[1] = 1; /* map UDP */
        put16(b + 4, G.port[k]);
        put16(b + 6, G.port[k]);
        put32(b + 8, life);
        plat_udp_send(G.usock, &to, b, 12);
        if (life) {
            uint8_t e[2] = {0, 0};
            plat_udp_send(G.usock, &to, e, 2);
        }
    }
}

static void opened(int method, const unsigned short ext[2], double now) {
    char ip[20] = "?";
    G.r.state = NETGATE_OPEN;
    G.r.method = method;
    G.r.ext_port[0] = ext[0];
    G.r.ext_port[1] = ext[1];
    G.renew_t = now + LEASE / 2;
    /* the other way given up once one opened the ports (UPnP still under way stops, unless in its own SOAP) */
    if (method != NETGATE_UPNP && G.up != UP_SOAP) {
        G.up = UP_DONE;
        if (G.tcp >= 0) plat_tcp_close(G.tcp), G.tcp = -1;
    }
    if (G.r.external_known) ip_text(G.r.external, ip, sizeof(ip));
    G.r.double_nat = G.r.external_known && private_ip(G.r.external) && !G.test;
    say("router: %s opened UDP %u -> %u and %u -> %u to this machine (the router's public address %s)%s",
        method == NETGATE_PCP ? "PCP" : method == NETGATE_NATPMP ? "NAT-PMP" : "UPnP IGD", ext[0], G.port[0], ext[1], G.port[1], ip,
        G.r.double_nat ? "; that address is private or shared: another router or the provider's NAT is in front, the port is not "
                         "open to the Internet"
                       : "");
}

static void pmp_frame(double now) {
    uint8_t d[128];
    PlatAddr from;
    int n;
    if (G.usock < 0 || G.pmp_dead) return;
    while ((n = plat_udp_recv(G.usock, &from, d, sizeof(d))) > 0) {
        int k, result = 0, version = 2, op = 0;
        unsigned short in = 0, ex = 0;
        uint32_t life = 0;
        unsigned char ip[4] = {0, 0, 0, 0};
        if (memcmp(from.ip, G.gw.ip, 4) != 0 || from.port != G.pmp_port) continue;
        if (!G.pmp_v0) {
            for (k = 0; k < 2; k++) {
                if (netgate_parse_pcp(d, n, G.nonce[k], &result, &in, &ex, &life, ip, &version)) break;
            }
            if (k == 2) continue;
            if (version == 0) {
                say("router: the gateway answers PCP with NAT-PMP: asking it in NAT-PMP");
                G.pmp_v0 = 1;
                G.pmp_tries = 0;
                G.pmp_t = 0;
                continue;
            }
            if (G.closing) continue;
            if ((result == 8 || result == 11) && !G.pcp_nopref[k]) {
                /* NO_RESOURCES, CANNOT_PROVIDE_EXTERNAL: the port suggested cannot be had; asked again with none */
                say("router: PCP has no room for UDP %u outside (result %d, %s): asked again with no preference for the public port",
                    G.port[k], result, result == 8 ? "NO_RESOURCES" : "CANNOT_PROVIDE_EXTERNAL");
                G.pcp_nopref[k] = 1;
                pmp_send(k, LEASE);
                continue;
            }
            if (result != 0) {
                static const char *const names[] = {"SUCCESS", "UNSUPP_VERSION", "NOT_AUTHORIZED", "MALFORMED_REQUEST", "UNSUPP_OPCODE",
                                                    "UNSUPP_OPTION", "MALFORMED_OPTION", "NETWORK_FAILURE", "NO_RESOURCES", "UNSUPP_PROTOCOL",
                                                    "USER_EX_QUOTA", "CANNOT_PROVIDE_EXTERNAL", "ADDRESS_MISMATCH", "EXCESSIVE_REMOTE_PEERS"};
                say("router: PCP refused the mapping of UDP %u (result %d%s%s)", G.port[k], result, result < 14 ? ", " : "",
                    result < 14 ? names[result] : "");
                G.pmp_dead = 1;
                continue;
            }
            if (in == G.port[k] && !G.pmp_ok[k] && ex) {
                G.pmp_ok[k] = 1;
                G.r.ext_port[k] = ex;
                if (ip[0] || ip[1] || ip[2] || ip[3]) memcpy(G.r.external, ip, 4), G.r.external_known = 1;
            }
        } else {
            if (!netgate_parse_natpmp(d, n, &op, &result, &in, &ex, &life, ip)) continue;
            /* a late answer to a PCP request (version 0, "unsupported version"): not an answer to NAT-PMP */
            if (G.closing || result == 1) continue;
            if (result != 0) {
                say("router: NAT-PMP refused (result %d)", result);
                G.pmp_dead = 1;
                continue;
            }
            if (op == 0) {
                memcpy(G.r.external, ip, 4);
                G.r.external_known = 1;
            } else if (op == 1) {
                for (k = 0; k < 2; k++) {
                    if (in == G.port[k] && !G.pmp_ok[k]) G.pmp_ok[k] = 1, G.r.ext_port[k] = ex;
                }
            }
        }
        if (G.pmp_ok[0] && G.pmp_ok[1] && G.r.state == NETGATE_WORKING) {
            unsigned short ext[2] = {G.r.ext_port[0], G.r.ext_port[1]};
            opened(G.pmp_v0 ? NETGATE_NATPMP : NETGATE_PCP, ext, now);
        }
    }
    if (G.r.state != NETGATE_WORKING || G.closing) return;
    /* RFC 6886's retries: 250 ms, then doubling; four tries in each version */
    if (now - G.pmp_t > 0.25 * (double)(1 << G.pmp_tries)) {
        int k;
        if (G.pmp_tries >= 4) {
            if (!G.pmp_dead) say("router: no answer to %s from %u.%u.%u.%u", G.pmp_v0 ? "NAT-PMP" : "PCP", G.gw.ip[0], G.gw.ip[1], G.gw.ip[2], G.gw.ip[3]);
            if (!G.pmp_v0) {
                G.pmp_v0 = 1;
                G.pmp_tries = 0;
                G.pmp_t = now;
                return;
            }
            G.pmp_dead = 1;
            return;
        }
        G.pmp_tries++;
        G.pmp_t = now;
        for (k = 0; k < 2; k++) {
            if (!G.pmp_ok[k]) pmp_send(k, LEASE);
        }
    }
}

/* ---- IPv6's pinholes by PCP ---- */

static void pcp6_send(int k, uint32_t life) {
    uint8_t b[60];
    PlatAddr to = G.r.gateway6;
    if (G.sock6 < 0) return;
    to.port = G.r.gateway6.port ? G.r.gateway6.port : 5351;
    memset(b, 0, sizeof(b));
    b[0] = 2;
    b[1] = 1; /* MAP */
    put32(b + 4, life);
    memcpy(b + 8, G.r.local6.ip, 16); /* the client's own address: IPv6's whole */
    memcpy(b + 24, G.nonce6[k], 12);
    b[36] = 17; /* UDP */
    put16(b + 40, G.port[k]);
    put16(b + 42, G.port[k]); /* the same port outside: no NAT, a pinhole */
    /* the suggested external address: IPv6's own (all zero: any, the router's choice; a firewall keeps this machine's) */
    plat_udp_send(G.sock6, &to, b, 60);
}

static void pcp6_frame(double now) {
    uint8_t d[128];
    PlatAddr from;
    int n;
    if (G.sock6 < 0 || G.p6_dead || G.r.state6 != NETGATE_WORKING) return;
    while ((n = plat_udp_recv(G.sock6, &from, d, sizeof(d))) > 0) {
        int k, result = 0, version = 2;
        unsigned short in = 0, ex = 0;
        uint32_t life = 0;
        unsigned char ip[4];
        if (!na_host_eq(&from, &G.r.gateway6)) continue;
        for (k = 0; k < 2; k++) {
            if (netgate_parse_pcp(d, n, G.nonce6[k], &result, &in, &ex, &life, ip, &version)) break;
        }
        if (k == 2 || version != 2) continue;
        if (result != 0) {
            static const char *const names[] = {"SUCCESS", "UNSUPP_VERSION", "NOT_AUTHORIZED", "MALFORMED_REQUEST", "UNSUPP_OPCODE",
                                                "UNSUPP_OPTION", "MALFORMED_OPTION", "NETWORK_FAILURE", "NO_RESOURCES", "UNSUPP_PROTOCOL",
                                                "USER_EX_QUOTA", "CANNOT_PROVIDE_EXTERNAL", "ADDRESS_MISMATCH", "EXCESSIVE_REMOTE_PEERS"};
            say("router: ipv6: PCP refused the pinhole of UDP %u (result %d%s%s)", G.port[k], result, result < 14 ? ", " : "", result < 14 ? names[result] : "");
            snprintf(G.r.why6, sizeof(G.r.why6), "the router's PCP refused the IPv6 pinhole (result %d)", result);
            G.p6_dead = 1;
            continue;
        }
        if (in == G.port[k]) G.p6_ok[k] = 1;
        if (G.p6_ok[0] && G.p6_ok[1] && G.r.state6 == NETGATE_WORKING) {
            G.r.state6 = NETGATE_OPEN;
            G.r.method6 = NETGATE_PCP;
            say("router: ipv6: PCP opened the firewall's pinholes of UDP %u and %u to this machine", G.port[0], G.port[1]);
        }
    }
    if (G.r.state6 != NETGATE_WORKING || G.p6_dead) return;
    if (now - G.p6_t > 0.25 * (double)(1 << G.p6_tries)) {
        int k;
        if (G.p6_tries >= 4) {
            say("router: ipv6: no answer to PCP from the IPv6 gateway");
            if (!G.r.why6[0]) str_copy(G.r.why6, sizeof(G.r.why6), "the IPv6 gateway does not answer PCP");
            G.p6_dead = 1;
            return;
        }
        G.p6_tries++;
        G.p6_t = now;
        for (k = 0; k < 2; k++) {
            if (!G.p6_ok[k]) pcp6_send(k, LEASE);
        }
    }
}

/* ---- UPnP IGD ---- */

static void ssdp_send(void) {
    char m[400];
    PlatAddr to = G.gw;
    int n;
    to.port = G.ssdp_port;
    n = snprintf(m, sizeof(m), "M-SEARCH * HTTP/1.1\r\nHOST: %u.%u.%u.%u:%u\r\nST: %s\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n\r\n", to.ip[0], to.ip[1], to.ip[2],
                 to.ip[3], to.port, k_ssdp_st);
    /* sent to the gateway's own address (a unicast M-SEARCH, UPnP Device Architecture 1.1), never to the LAN's group */
    if (G.ssock >= 0) plat_udp_send(G.ssock, &to, m, n);
}

static void tcp_start(const char *method, const char *path, const char *action, const char *body) {
    PlatAddr to = G.gw;
    int bl = body ? (int)strlen(body) : 0;
    to.port = G.http_port;
    if (G.tcp >= 0) plat_tcp_close(G.tcp);
    if (action)
        G.req_n = snprintf(G.req, sizeof(G.req),
                           "%s %s HTTP/1.1\r\nHOST: %u.%u.%u.%u:%u\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\nSOAPACTION: \"%s#%s\"\r\n"
                           "CONTENT-LENGTH: %d\r\nCONNECTION: close\r\nUSER-AGENT: Open-rFactor UPnP/1.1\r\n\r\n%s",
                           method, path, to.ip[0], to.ip[1], to.ip[2], to.ip[3], to.port, G.service, action, bl, body ? body : "");
    else
        G.req_n = snprintf(G.req, sizeof(G.req), "%s %s HTTP/1.1\r\nHOST: %u.%u.%u.%u:%u\r\nCONNECTION: close\r\nUSER-AGENT: Open-rFactor UPnP/1.1\r\n\r\n",
                           method, path, to.ip[0], to.ip[1], to.ip[2], to.ip[3], to.port);
    if (G.req_n < 0 || G.req_n >= (int)sizeof(G.req)) G.req_n = 0;
    G.req_sent = 0;
    G.resp_n = 0;
    G.tcp = plat_tcp_connect(&to);
    G.up_t = 0;
}

/* The pinholes' SOAP (k 0, 1: AddPinhole of each port; 2, 3: DeletePinhole): the IPv6 firewall's service, over the
   IPv4 gateway's HTTP as its description gave it. */
static void soap6_step(int k) {
    char body[1200], path[256], ip6[48];
    unsigned short port;
    const char *action = k < 2 ? "AddPinhole" : "DeletePinhole";
    const char *svc = k_services6[0];
    int n;
    PlatAddr to = G.gw;
    if (!url_split(G.control6, G.gw.ip, &port, path, sizeof(path))) {
        G.up6 = 2;
        return;
    }
    na_host_text(&G.r.local6, ip6, sizeof(ip6));
    if (k < 2)
        snprintf(body, sizeof(body),
                 "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                 "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:AddPinhole xmlns:u=\"%s\"><RemoteHost></RemoteHost>"
                 "<RemotePort>0</RemotePort><InternalClient>%s</InternalClient><InternalPort>%u</InternalPort><Protocol>17</Protocol>"
                 "<LeaseTime>%d</LeaseTime></u:AddPinhole></s:Body></s:Envelope>\r\n",
                 svc, ip6, G.port[k], LEASE);
    else
        snprintf(body, sizeof(body),
                 "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                 "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:DeletePinhole xmlns:u=\"%s\"><UniqueID>%u</UniqueID>"
                 "</u:DeletePinhole></s:Body></s:Envelope>\r\n",
                 svc, G.pin_id[k - 2]);
    to.port = port;
    if (G.tcp >= 0) plat_tcp_close(G.tcp);
    n = snprintf(G.req, sizeof(G.req),
                 "POST %s HTTP/1.1\r\nHOST: %u.%u.%u.%u:%u\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\nSOAPACTION: \"%s#%s\"\r\n"
                 "CONTENT-LENGTH: %d\r\nCONNECTION: close\r\nUSER-AGENT: Open-rFactor UPnP/1.1\r\n\r\n%s",
                 path, to.ip[0], to.ip[1], to.ip[2], to.ip[3], to.port, svc, action, (int)strlen(body), body);
    G.req_n = n > 0 && n < (int)sizeof(G.req) ? n : 0;
    G.req_sent = 0;
    G.resp_n = 0;
    G.tcp = plat_tcp_connect(&to);
    G.up_t = 0;
    G.up6_k = k;
    G.up6 = 1;
}

static int tcp_frame(double now);

/* The pinholes' exchange: once IPv4's UPnP is over (its HTTP free), and again at the end (their DeletePinhole). */
static void upnp6_frame(double now) {
    int r, status = 0, bl = 0, code = 0;
    const uint8_t *body = 0;
    char desc[96] = "", v[24];
    if (G.up6 != 1) return;
    r = tcp_frame(now);
    if (r == 0) return;
    if (r < 0 || !netgate_parse_http(G.resp, G.resp_n, &status, &body, &bl, G.scratch, RESP_MAX)) {
        say("router: ipv6: UPnP: no usable answer over HTTP from the gateway");
        if (G.up6_k < 2 && G.r.state6 == NETGATE_WORKING && !G.r.why6[0]) str_copy(G.r.why6, sizeof(G.r.why6), "the router's UPnP did not answer");
        G.up6 = 2;
        return;
    }
    netgate_parse_soap((const char *)body, bl, &code, 0);
    if (status != 200 || code) netgate_parse_soap_value((const char *)body, bl, "errorDescription", desc, sizeof(desc));
    if (G.up6_k >= 2) {
        /* the end: the next pinhole given back */
        if (G.up6_k == 2 && G.pin_ok[1]) {
            soap6_step(3);
            return;
        }
        say("router: ipv6: UPnP: the firewall's pinholes given back");
        G.up6 = 2;
        return;
    }
    if (status != 200 || code) {
        if (code == 702) {
            /* FirewallDisabled: nothing to open, everything comes in already */
            say("router: ipv6: UPnP: the router's IPv6 firewall is off (error 702): UDP %u and %u come in as they are", G.port[0], G.port[1]);
            G.r.state6 = NETGATE_OPEN;
            G.r.method6 = NETGATE_UPNP;
            G.up6 = 2;
            return;
        }
        say("router: ipv6: UPnP refused the pinhole of UDP %u (AddPinhole, HTTP %d, error %d%s%s%s)", G.port[G.up6_k], status, code, desc[0] ? ": \"" : "",
            desc, desc[0] ? "\"" : "");
        snprintf(G.r.why6, sizeof(G.r.why6), "the router refused the IPv6 pinhole (UPnP error %d%s%s)", code ? code : status, desc[0] ? ", " : "", desc);
        G.up6 = 2;
        return;
    }
    {
        long id = netgate_parse_soap_value((const char *)body, bl, "UniqueID", v, sizeof(v)) ? strtol(v, 0, 10) : -1;
        if (id < 0 || id > 65535) {
            say("router: ipv6: UPnP: AddPinhole answered without its identifier: not used");
            G.up6 = 2;
            return;
        }
        G.pin_id[G.up6_k] = (unsigned)id;
        G.pin_ok[G.up6_k] = 1;
    }
    if (G.up6_k == 0) {
        soap6_step(1);
        return;
    }
    G.up6 = 2;
    if (G.r.state6 == NETGATE_WORKING) {
        G.r.state6 = NETGATE_OPEN;
        G.r.method6 = NETGATE_UPNP;
        say("router: ipv6: UPnP opened the firewall's pinholes of UDP %u and %u to this machine (WANIPv6FirewallControl)", G.port[0], G.port[1]);
    }
}

static void soap_step(void) {
    char body[1200], path[256];
    unsigned short port;
    const char *action;
    char ip[20];
    if (!url_split(G.control, G.gw.ip, &port, path, sizeof(path))) {
        G.up = UP_FAIL;
        return;
    }
    G.http_port = port;
    ip_text(G.local.ip, ip, sizeof(ip));
    if (G.soap == SOAP_ADD0 || G.soap == SOAP_ADD1 || G.soap == SOAP_ANY0 || G.soap == SOAP_ANY1) {
        /* The arguments in the service's order (WANIPConnection v1 and v2: NewRemoteHost empty, the wildcard; the internal
           client this machine itself, as v2 requires of a control point; a lease of an hour, 1 to 604800 s in v2), one
           AddPortMapping, or v2's AddAnyPortMapping with the same arguments, which lets the router choose the public port */
        int any = G.soap == SOAP_ANY0 || G.soap == SOAP_ANY1, k = any ? G.soap - SOAP_ANY0 : G.soap - SOAP_ADD0;
        action = any ? "AddAnyPortMapping" : "AddPortMapping";
        snprintf(body, sizeof(body),
                 "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                 "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%s xmlns:u=\"%s\"><NewRemoteHost></NewRemoteHost>"
                 "<NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%u</NewInternalPort>"
                 "<NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>Open-rFactor</NewPortMappingDescription>"
                 "<NewLeaseDuration>%d</NewLeaseDuration></u:%s></s:Body></s:Envelope>\r\n",
                 action, G.service, G.up_ext[k] ? G.up_ext[k] : G.port[k], G.port[k], ip, G.lease0 ? 0 : LEASE, action);
    } else if (G.soap == SOAP_CHK0 || G.soap == SOAP_CHK1) {
        /* the router's own table read back for the public port it said it opened */
        int k = G.soap - SOAP_CHK0;
        action = "GetSpecificPortMappingEntry";
        snprintf(body, sizeof(body),
                 "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                 "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:GetSpecificPortMappingEntry xmlns:u=\"%s\">"
                 "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>"
                 "</u:GetSpecificPortMappingEntry></s:Body></s:Envelope>\r\n",
                 G.service, G.up_ext[k] ? G.up_ext[k] : G.port[k]);
    } else if (G.soap == SOAP_EXT) {
        action = "GetExternalIPAddress";
        snprintf(body, sizeof(body),
                 "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                 "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:GetExternalIPAddress xmlns:u=\"%s\">"
                 "</u:GetExternalIPAddress></s:Body></s:Envelope>\r\n",
                 G.service);
    } else {
        int k = G.soap - SOAP_DEL0;
        action = "DeletePortMapping";
        snprintf(body, sizeof(body),
                 "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                 "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:DeletePortMapping xmlns:u=\"%s\"><NewRemoteHost></NewRemoteHost>"
                 "<NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol></u:DeletePortMapping></s:Body></s:Envelope>\r\n",
                 G.service, G.up_ext[k] ? G.up_ext[k] : G.port[k]);
    }
    tcp_start("POST", path, action, body);
}

/* The HTTP exchange under way: 1 when its answer is complete (in G.resp), -1 failed, 0 waiting. */
static int tcp_frame(double now) {
    int st, r;
    if (G.tcp < 0) return -1;
    if (G.up_t <= 0) G.up_t = now;
    if (now - G.up_t > 4.0) return -1;
    st = plat_tcp_state(G.tcp);
    if (st < 0) return -1;
    if (st == 0) return 0;
    while (G.req_sent < G.req_n) {
        r = plat_tcp_send(G.tcp, G.req + G.req_sent, G.req_n - G.req_sent);
        if (r < 0) return -1;
        if (r == 0) return 0;
        G.req_sent += r;
    }
    for (;;) {
        if (G.resp_n >= RESP_MAX) return -1;
        r = plat_tcp_recv(G.tcp, G.resp + G.resp_n, RESP_MAX - G.resp_n);
        if (r > 0) {
            G.resp_n += r;
            continue;
        }
        if (r < 0) break; /* closed by the router: the answer is whole */
        {
            /* still open: whole once its Content-Length is there */
            int status;
            const uint8_t *body;
            int bl;
            G.resp[G.resp_n] = 0;
            if (netgate_parse_http(G.resp, G.resp_n, &status, &body, &bl, G.scratch, RESP_MAX)) {
                char v[32];
                if (header_value((const char *)G.resp, (int)(body - G.resp), "Content-Length", v, sizeof(v)) && body + bl <= G.resp + G.resp_n) return 1;
            }
        }
        return 0;
    }
    plat_tcp_close(G.tcp);
    G.tcp = -1;
    return G.resp_n > 0 ? 1 : -1;
}

static void upnp_frame(double now) {
    if (G.up == UP_IDLE || G.up == UP_DONE || G.up == UP_FAIL) return;
    if (G.up == UP_SSDP) {
        uint8_t d[2048];
        PlatAddr from;
        int n;
        char loc[300];
        while (G.ssock >= 0 && (n = plat_udp_recv(G.ssock, &from, d, sizeof(d) - 1)) > 0) {
            d[n] = 0;
            if (memcmp(from.ip, G.gw.ip, 4) != 0) continue; /* only the gateway */
            if (!netgate_parse_ssdp(d, n, G.gw.ip, loc, sizeof(loc))) continue;
            if (!url_split(loc, G.gw.ip, &G.http_port, G.loc_path, sizeof(G.loc_path))) continue;
            say("router: UPnP: the gateway's device at %s", loc);
            G.up = UP_DESC;
            tcp_start("GET", G.loc_path, 0, 0);
            return;
        }
        if (now - G.up_t > 1.0) {
            if (++G.ssdp_tries > 3) {
                say("router: UPnP: no answer from the gateway's SSDP (port %u)", G.ssdp_port);
                G.up = UP_FAIL;
                return;
            }
            G.up_t = now;
            ssdp_send();
        }
        return;
    }
    {
        int r = tcp_frame(now), status = 0, bl = 0;
        const uint8_t *body = 0;
        if (r == 0) return;
        if (r < 0 || !netgate_parse_http(G.resp, G.resp_n, &status, &body, &bl, G.scratch, RESP_MAX)) {
            say("router: UPnP: no usable answer over HTTP from the gateway");
            G.up = UP_FAIL;
            return;
        }
        if (G.up == UP_DESC) {
            if (G.v6 && status == 200 &&
                netgate_parse_description6((const char *)body, bl, G.gw.ip, G.http_port, G.control6, sizeof(G.control6)))
                say("router: ipv6: UPnP: %s at %s", k_services6[0], G.control6);
            if (status != 200 ||
                !netgate_parse_description((const char *)body, bl, G.gw.ip, G.http_port, G.control, sizeof(G.control), G.service, sizeof(G.service))) {
                say("router: UPnP: the gateway's device has no WANIPConnection or WANPPPConnection on its own address");
                G.up = UP_FAIL;
                return;
            }
            say("router: UPnP: %s at %s", G.service, G.control);
            G.v2 = strstr(G.service, "WANIPConnection:2") != 0;
            G.up_ext[0] = G.port[0];
            G.up_ext[1] = G.port[1];
            G.up = UP_SOAP;
            G.soap = SOAP_ADD0;
            soap_step();
            return;
        }
        if (G.up == UP_SOAP) {
            int code = 0;
            unsigned char ext[4] = {0, 0, 0, 0};
            char desc[96] = "";
            netgate_parse_soap((const char *)body, bl, &code, ext);
            if (status != 200 || code) netgate_parse_soap_value((const char *)body, bl, "errorDescription", desc, sizeof(desc));
            if ((G.soap <= SOAP_ADD1 || G.soap == SOAP_ANY0 || G.soap == SOAP_ANY1) && (status != 200 || code)) {
                int any = G.soap >= SOAP_ANY0, k = any ? G.soap - SOAP_ANY0 : G.soap - SOAP_ADD0;
                if (code == 725 && !G.lease0 && !G.v2) {
                    /* OnlyPermanentLeasesSupported (v1): asked again with a lease of 0, given back at the server's end */
                    G.lease0 = 1;
                    soap_step();
                    return;
                }
                say("router: UPnP refused to open UDP %u (%s, HTTP %d, error %d%s%s%s)", G.port[k], any ? "AddAnyPortMapping" : "AddPortMapping",
                    status, code, desc[0] ? ": \"" : "", desc, desc[0] ? "\"" : "");
                if (!any && G.v2 && code != 606 && G.r.state == NETGATE_WORKING) {
                    /* v2: the router asked to choose the public port itself (a shared public address forwards a range) */
                    say("router: UPnP IGD v2: asking it for any public port to UDP %u (AddAnyPortMapping)", G.port[k]);
                    G.soap = SOAP_ANY0 + k;
                    soap_step();
                    return;
                }
                snprintf(G.r.why, sizeof(G.r.why), "the router refused UPnP (error %d%s%s)", code ? code : status, desc[0] ? ", " : "", desc);
                G.up = UP_FAIL;
                return;
            }
            if (G.soap == SOAP_ANY0 || G.soap == SOAP_ANY1) {
                /* its answer: the public port it reserved */
                int k = G.soap - SOAP_ANY0;
                char v[16];
                long port = netgate_parse_soap_value((const char *)body, bl, "NewReservedPort", v, sizeof(v)) ? strtol(v, 0, 10) : 0;
                if (port < 1 || port > 65535) {
                    say("router: UPnP: AddAnyPortMapping answered without a public port: not used");
                    snprintf(G.r.why, sizeof(G.r.why), "the router's AddAnyPortMapping named no public port");
                    G.up = UP_FAIL;
                    return;
                }
                G.up_ext[k] = (unsigned short)port;
                say("router: UPnP: the router reserved public UDP %ld for UDP %u (asked %u)", port, G.port[k], G.port[k]);
                G.soap = k == 0 ? SOAP_ADD1 : SOAP_EXT;
                soap_step();
                return;
            }
            if (G.soap == SOAP_CHK0 || G.soap == SOAP_CHK1) {
                /* the table's entry for that public port: this machine's port, else the router's word is not enough */
                int k = G.soap - SOAP_CHK0;
                char vp[16] = "", vc[24] = "", ipl[20];
                long in = netgate_parse_soap_value((const char *)body, bl, "NewInternalPort", vp, sizeof(vp)) ? strtol(vp, 0, 10) : -1;
                netgate_parse_soap_value((const char *)body, bl, "NewInternalClient", vc, sizeof(vc));
                ip_text(G.local.ip, ipl, sizeof(ipl));
                if (status == 200 && !code && in == G.port[k] && (!vc[0] || strcmp(vc, ipl) == 0)) {
                    G.soap = k == 0 ? SOAP_ADD1 : SOAP_EXT;
                    soap_step();
                    return;
                }
                if ((status != 200 || code) && code != 714) {
                    /* a router that cannot be asked about its table (401 Invalid Action, 602 not implemented...): its word */
                    say("router: UPnP: its table cannot be read (HTTP %d, error %d%s%s%s): taken at its word for UDP %u", status, code,
                        desc[0] ? ": \"" : "", desc, desc[0] ? "\"" : "", G.up_ext[k]);
                    G.soap = k == 0 ? SOAP_ADD1 : SOAP_EXT;
                    soap_step();
                    return;
                }
                say("router: UPnP answered that public UDP %u is open to UDP %u, but its table %s: not used (another public port than the one "
                    "asked, which UPnP IGD v1 does not tell)",
                    G.up_ext[k], G.port[k], code == 714 ? "has no such entry" : "sends it to another machine or port");
                snprintf(G.r.why, sizeof(G.r.why), "the router's UPnP said public UDP %u was open, but its table does not send it to this machine",
                         G.up_ext[k]);
                /* what it may have opened given back (DeletePortMapping), then UPnP has failed */
                G.undo = 1;
                G.soap = SOAP_DEL0;
                soap_step();
                return;
            }
            if (G.soap == SOAP_EXT && status == 200 && (ext[0] || ext[1] || ext[2] || ext[3])) {
                memcpy(G.r.external, ext, 4);
                G.r.external_known = 1;
            }
            if (G.soap >= SOAP_DEL0) {
                if (G.soap == SOAP_DEL1) {
                    say("router: UPnP: public UDP %u and %u (to %u and %u) given back", G.up_ext[0], G.up_ext[1], G.port[0], G.port[1]);
                    G.up = G.undo ? UP_FAIL : UP_DONE;
                    return;
                }
                G.soap++;
                soap_step();
                return;
            }
            if (G.soap == SOAP_EXT) {
                unsigned short ext2[2] = {G.up_ext[0], G.up_ext[1]};
                G.up = UP_DONE;
                if (G.r.state == NETGATE_WORKING) opened(NETGATE_UPNP, ext2, now);
                return;
            }
            if (G.soap == SOAP_ADD0 || G.soap == SOAP_ADD1) {
                /* opened by AddPortMapping: the table read back before it is used (a renewal needs no check) */
                if (G.r.state == NETGATE_WORKING) {
                    G.soap = SOAP_CHK0 + (G.soap - SOAP_ADD0);
                    soap_step();
                    return;
                }
                if (G.soap == SOAP_ADD1) {
                    G.up = UP_DONE;
                    return;
                }
            }
            G.soap++;
            soap_step();
        }
    }
}

/* ---- the whole ---- */

static int g_gate_loop_only;

void netgate_loopback_only(int on) {
    g_gate_loop_only = on != 0;
}

static int g_gate_loop_only_v6(void) {
    return g_gate_loop_only;
}

/* IPv6's gateway and this machine's global address (a test's on the loopback: "[::1]:P", PCP at P + 1); its PCP asked. */
static void open6(const char *test6, double now) {
    PlatAddr any;
    int k;
    G.r.state6 = NETGATE_IDLE;
    memset(&any, 0, sizeof(any));
    any.v6 = 1;
    if (test6 && test6[0]) {
        PlatAddr t;
        if (!na_parse(test6, &t) || !t.v6 || !na_loopback(&t) || t.port > 65534) {
            str_copy(G.r.why6, sizeof(G.r.why6), "a test's IPv6 gateway must be on the loopback");
            return;
        }
        G.r.gateway6 = t;
        G.r.gateway6.port = (unsigned short)(t.port + 1);
        na_set_loopback(&G.r.local6, 1);
        na_set_loopback(&any, 1);
    } else if (g_gate_loop_only_v6()) {
        return; /* a test run without a test's IPv6 gateway asks none */
    } else if (!plat_net_gateway6(&G.r.gateway6, &G.r.local6)) {
        say("router: ipv6: no global IPv6 address: no pinhole to ask");
        return;
    } else {
        G.r.gateway6.port = 5351;
        /* no gateway named by the system: no PCP (UPnP's firewall service may still be asked) */
        if (!G.r.gateway6.v6) G.p6_dead = 1;
    }
    G.r.state6 = NETGATE_WORKING;
    for (k = 0; k < 2; k++) plat_random(G.nonce6[k], 12);
    /* from this machine's global address itself (a link-local gateway would else see a link-local source, which PCP
       refuses: ADDRESS_MISMATCH, RFC 6887 8.1) */
    if (!(test6 && test6[0])) any = G.r.local6, any.port = 0;
    G.sock6 = plat_udp_open(&any, 0);
    G.p6_t = 0;
    G.p6_tries = 0;
    {
        char a[64], b[64];
        na_host_text(&G.r.gateway6, a, sizeof(a));
        na_host_text(&G.r.local6, b, sizeof(b));
        say("router: ipv6: asking the IPv6 gateway %s (and no other machine) to open its firewall to UDP %u and %u of %s: PCP, and UPnP's "
            "WANIPv6FirewallControl when its description has it",
            a, G.port[0], G.port[1], b);
    }
    (void)now;
}

void netgate_open(const unsigned short port[2], const char *test, int v6, const char *test6, NetGateLog log, double now) {
    PlatAddr any;
    int k;
    netgate_close(now);
    if (G.usock >= 0) plat_udp_close(G.usock);
    if (G.ssock >= 0) plat_udp_close(G.ssock);
    if (G.sock6 >= 0) plat_udp_close(G.sock6);
    if (G.tcp >= 0) plat_tcp_close(G.tcp);
    memset(&G, 0, sizeof(G));
    G.usock = G.ssock = G.tcp = G.sock6 = -1;
    G.log = log;
    G.port[0] = port[0];
    G.port[1] = port[1];
    G.ssdp_port = 1900;
    G.pmp_port = 5351;
    G.on = 1;
    G.t0 = now;
    G.r.state = NETGATE_WORKING;
    G.v6 = v6;
    if (v6) open6(test6, now);
    memset(&any, 0, sizeof(any));
    if (test && test[0]) {
        unsigned v[4], p;
        if (sscanf(test, "%3u.%3u.%3u.%3u:%5u", &v[0], &v[1], &v[2], &v[3], &p) != 5 || v[0] != 127 || p < 1 || p > 65534) {
            G.r.state = NETGATE_FAILED;
            str_copy(G.r.why, sizeof(G.r.why), "a test's gateway must be on the loopback");
            return;
        }
        G.test = 1;
        for (k = 0; k < 4; k++) G.gw.ip[k] = G.local.ip[k] = (unsigned char)v[k];
        G.ssdp_port = (unsigned short)p;
        G.pmp_port = (unsigned short)(p + 1);
        any.ip[0] = 127, any.ip[3] = 1;
    } else if (g_gate_loop_only) {
        /* A test run reaches nothing outside this machine: not the real router either (1 December 2026: a test host
           without "mpgateway=" asked this PC's own router, which refused). */
        G.r.state = NETGATE_FAILED;
        str_copy(G.r.why, sizeof(G.r.why), "a test run asks no router but a test's on the loopback (mpgateway=127.0.0.1:P)");
        say("router: not asked: a test run asks no router but a test's on the loopback (mpgateway=127.0.0.1:P)");
        return;
    } else if (!plat_net_gateway(&G.gw, &G.local)) {
        G.r.state = NETGATE_FAILED;
        str_copy(G.r.why, sizeof(G.r.why), "this machine has no default gateway");
        say("router: this machine has no default gateway: nothing to ask");
        return;
    }
    G.r.gateway = G.gw;
    for (k = 0; k < 2; k++) plat_random(G.nonce[k], 12);
    G.usock = plat_udp_open(&any, 0);
    G.ssock = plat_udp_open(&any, 0);
    say("router: asking the default gateway %u.%u.%u.%u (and no other machine) to forward UDP %u and %u to %u.%u.%u.%u: PCP / NAT-PMP and UPnP IGD",
        G.gw.ip[0], G.gw.ip[1], G.gw.ip[2], G.gw.ip[3], port[0], port[1], G.local.ip[0], G.local.ip[1], G.local.ip[2], G.local.ip[3]);
    G.pmp_t = 0;
    G.up = UP_SSDP;
    G.up_t = now;
    ssdp_send();
}

int netgate_busy(void) {
    return G.closing && (G.up == UP_SOAP || G.up6 == 1 || (G.pin_ok[0] && !G.pin_closing && G.r.method6 == NETGATE_UPNP));
}

void netgate_close(double now) {
    if (!G.on || G.closing) return;
    G.closing = 1;
    if (G.r.state6 == NETGATE_OPEN) {
        if (G.r.method6 == NETGATE_PCP) {
            pcp6_send(0, 0);
            pcp6_send(1, 0);
            say("router: ipv6: the firewall's pinholes of UDP %u and %u given back (PCP, a lifetime of 0)", G.port[0], G.port[1]);
        } else if (G.r.method6 == NETGATE_UPNP && G.pin_ok[0] && G.r.method != NETGATE_UPNP) {
            /* (with IPv4's UPnP mappings to give back too, their DeletePortMapping first: the pinholes' after them) */
            G.pin_closing = 1;
            soap6_step(2);
        }
    }
    G.r.state6 = G.r.state6 == NETGATE_IDLE ? NETGATE_IDLE : NETGATE_CLOSED;
    if (G.r.state != NETGATE_OPEN) {
        G.on = 0;
        G.r.state = NETGATE_CLOSED;
        return;
    }
    if (G.r.method == NETGATE_PCP || G.r.method == NETGATE_NATPMP) {
        int k;
        G.pmp_v0 = G.r.method == NETGATE_NATPMP;
        for (k = 0; k < 2; k++) pmp_send(k, 0);
        say("router: UDP %u and %u given back (%s, a lifetime of 0)", G.port[0], G.port[1], G.pmp_v0 ? "NAT-PMP" : "PCP");
        G.on = 0;
    } else if (G.r.method == NETGATE_UPNP) {
        G.up = UP_SOAP;
        G.soap = SOAP_DEL0;
        soap_step();
    }
    G.r.state = NETGATE_CLOSED;
    (void)now;
}

void netgate_frame(double now) {
    if (!G.on && !(G.closing && (G.up == UP_SOAP || G.up6 == 1))) return;
    if (G.closing) {
        if (G.up6 == 1) {
            upnp6_frame(now);
            return;
        }
        upnp_frame(now);
        /* IPv4's mappings given back: the pinholes' turn */
        if (G.up != UP_SOAP && G.pin_ok[0] && !G.pin_closing && G.r.method6 == NETGATE_UPNP) {
            G.pin_closing = 1;
            soap6_step(2);
            return;
        }
        if (G.up != UP_SOAP && G.tcp >= 0 && G.up6 != 1) plat_tcp_close(G.tcp), G.tcp = -1;
        return;
    }
    pmp_frame(now);
    pcp6_frame(now);
    upnp_frame(now);
    /* IPv6's pinholes by UPnP once IPv4's exchange is over and PCP did not open them */
    if (G.v6 && G.r.state6 == NETGATE_WORKING && G.control6[0] && G.up6 == 0 && (G.up == UP_DONE || G.up == UP_FAIL) && G.p6_dead) soap6_step(0);
    upnp6_frame(now);
    if (G.r.state6 == NETGATE_WORKING && G.p6_dead && (G.up6 == 2 || (!G.control6[0] && (G.up == UP_DONE || G.up == UP_FAIL)))) {
        G.r.state6 = NETGATE_FAILED;
        if (!G.r.why6[0]) str_copy(G.r.why6, sizeof(G.r.why6), "the router opened no IPv6 pinhole (neither PCP nor UPnP)");
        say("router: ipv6: the firewall's pinholes could not be opened: %s (the rendezvous through the DHT still gets through it)", G.r.why6);
    }
    if (G.r.state == NETGATE_OPEN) {
        if (G.tcp >= 0 && G.up != UP_SOAP) plat_tcp_close(G.tcp), G.tcp = -1;
        if (now > G.renew_t) {
            /* renewed before its hour ends */
            G.renew_t = now + LEASE / 2;
            if (G.r.method == NETGATE_UPNP) {
                G.up = UP_SOAP;
                G.soap = SOAP_ADD0;
                soap_step();
            } else {
                pmp_send(0, LEASE);
                pmp_send(1, LEASE);
            }
        }
        return;
    }
    if (G.r.state == NETGATE_WORKING && ((G.pmp_dead && (G.up == UP_FAIL || G.up == UP_DONE)) || now - G.t0 > TOTAL_TIME)) {
        G.r.state = NETGATE_FAILED;
        if (!G.r.why[0]) str_copy(G.r.why, sizeof(G.r.why), "the router answered neither PCP, NAT-PMP nor UPnP");
        say("router: the ports could not be opened: %s", G.r.why);
    }
}

void netgate_result(NetGateResult *out) {
    *out = G.r;
}
