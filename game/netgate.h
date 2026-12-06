/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "plat.h"

#include <stddef.h>
#include <stdint.h>

/* The player's own router (docs/MULTIPLAYER.md, step 4; manual, "The Internet list (step 4)"): a server asks its
   default gateway, and only it, to forward its two UDP ports (the game's Port Start and Query Port Start) to this
   machine, by PCP (RFC 6887), NAT-PMP (RFC 6886) or UPnP IGD (the UPnP Forum's InternetGatewayDevice, WANIPConnection
   or WANPPPConnection), whichever answers first, and closes them again when the server ends. Everything it reads from
   the router (SSDP's answer, the device's description in XML, the SOAP answers over HTTP, PCP's and NAT-PMP's
   datagrams) is bounded (64 KiB at most, a fixed number of tags) and fuzzed (tools/netfuzz); an address the router
   names that is not the gateway's is refused. No other machine is ever asked: no service, no relay.  It runs on the
   main thread, one step each frame (netgate_frame), through plat.h's sockets: never a wait.

   IPv6 (docs/MULTIPLAYER.md, "Step 4: IPv6"): a home router has no NAT in IPv6, only a firewall that lets in what this
   machine sent out to. Its pinholes are asked beside the IPv4 ports: PCP's MAP over IPv6 to the IPv6 default gateway
   (RFC 6887: a firewall's mapping is a pinhole), and UPnP IGD v2's WANIPv6FirewallControl (AddPinhole, DeletePinhole at
   the end) when the router's description has it; state6 says the outcome (a router that refuses both still lets the
   rendezvous through the DHT in: its firewall opens for what this machine sends). */

enum { NETGATE_IDLE = 0, NETGATE_WORKING = 1, NETGATE_OPEN = 2, NETGATE_FAILED = 3, NETGATE_CLOSED = 4 };
enum { NETGATE_NONE = 0, NETGATE_PCP = 1, NETGATE_NATPMP = 2, NETGATE_UPNP = 3 };

typedef struct NetGateResult {
    int state;              /* NETGATE_* */
    int method;             /* the protocol that opened the ports */
    PlatAddr gateway;       /* the default gateway asked */
    unsigned char external[4]; /* the router's public address as it says (0.0.0.0 unknown) */
    int external_known;
    int double_nat;         /* the router's public address is itself private or shared (10/8, 172.16/12, 192.168/16,
                               100.64/10): another router or the provider's NAT is in front of it */
    unsigned short ext_port[2]; /* the public ports given to the two internal ones */
    char why[160];          /* a failure's reason, in English */
    /* IPv6's pinholes: NETGATE_* (IDLE: this machine has no IPv6 gateway or ~IPv6 off), the protocol that opened them, the
       gateway asked and this machine's global address, a failure's reason. */
    int state6, method6;
    PlatAddr gateway6, local6;
    char why6[160];
} NetGateResult;

typedef void (*NetGateLog)(const char *line);

/* Asked to forward these UDP ports (the internal ports, kept the same outside when the router allows) to this machine.
   test: a test run's simulated gateway on the loopback ("127.0.0.1:PORT": SSDP at PORT, PCP / NAT-PMP at PORT + 1),
   0 the machine's default gateway. v6: the IPv6 pinholes asked too (~IPv6); test6: a test's IPv6 gateway ("[::1]:PORT":
   PCP at PORT + 1), 0 the machine's IPv6 default gateway. */
void netgate_open(const unsigned short port[2], const char *test, int v6, const char *test6, NetGateLog log, double now);
/* A test run (autotest.txt: every socket on the loopback): the machine's own default gateway is then never asked, only a
   test's gateway on the loopback (tools/natsim.py); without one the router is not asked at all (netgate_open fails at
   once, said in the log). */
void netgate_loopback_only(int on);
/* The ports given back (DeletePortMapping, or a lifetime of 0), at the server's end; netgate_busy: 1 while UPnP's giving
   back is under way (netgate_frame still to be called: the program's end waits for it, net_shutdown). */
void netgate_close(double now);
int netgate_busy(void);
void netgate_frame(double now);
void netgate_result(NetGateResult *out);

/* The readers, for tools/netfuzz: each returns 1 when it read something usable. */
int netgate_parse_ssdp(const uint8_t *d, int n, const unsigned char gw[4], char *location, size_t cap);
int netgate_parse_http(const uint8_t *d, int n, int *status, const uint8_t **body, int *body_len, uint8_t *scratch, int scratch_cap);
int netgate_parse_description(const char *xml, int n, const unsigned char gw[4], int gw_port, char *control, size_t ccap, char *service, size_t scap);
/* The same description's WANIPv6FirewallControl:1 (IPv6's pinholes), its control URL on the gateway's address. */
int netgate_parse_description6(const char *xml, int n, const unsigned char gw[4], int gw_port, char *control, size_t ccap);
int netgate_parse_soap(const char *xml, int n, int *error_code, unsigned char external[4]);
/* A SOAP answer's value by its tag (errorDescription, NewReservedPort, NewInternalPort, NewInternalClient): printable
   ASCII of at most cap - 1 bytes; 1 found. */
int netgate_parse_soap_value(const char *xml, int n, const char *tag, char *out, size_t cap);
int netgate_parse_natpmp(const uint8_t *d, int n, int *op, int *result, unsigned short *internal, unsigned short *external, uint32_t *lifetime,
                         unsigned char ext_ip[4]);
int netgate_parse_pcp(const uint8_t *d, int n, const uint8_t nonce[12], int *result, unsigned short *internal, unsigned short *external,
                      uint32_t *lifetime, unsigned char ext_ip[4], int *version);
