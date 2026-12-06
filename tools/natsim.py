# SPDX-License-Identifier: GPL-3.0-or-later
"""A home router simulated on the loopback for the Internet list's tests (docs/MULTIPLAYER.md, step 4, "How to try it"):
a NAT in front of one or more rfpc and, beside it, the router's PCP, NAT-PMP and UPnP IGD. Everything is bound to
127.0.0.1 and ::1; nothing leaves the machine.

    python -I tools/natsim.py --ctrl PORT [--mode cone|symmetric|pool] [--router PORT --proto all|pcp|natpmp|upnp|none|refuse|userbox]
                              [--igd 1|2] [--range LO-HI] [--loss P] [--secs N] [--name NAME]

The NAT. An rfpc started with the test word "mpnat=127.0.0.1:PORT" sends each datagram to the control port with its
destination in a prefix (its family, 4 or 6, on a byte; its 4 or 16 address bytes; its port big-endian) and takes only
the datagrams that come from the control port, their true sender in the same prefix: it is behind this NAT as behind a
home router. The control port listens on 127.0.0.1 and on ::1 (an rfpc with IPv6, "mpipv6=1", sends its IPv6
datagrams to the latter). For each inside socket the NAT keeps a public socket per family (cone: one per inside socket
whatever the destination, endpoint-independent mapping; symmetric: one per destination, as some mobile and
carrier-grade NATs do; pool: two public addresses, 127.0.0.1 and 127.0.0.2, the destination choosing one, the inside
socket's port the same on both: two nodes of the DHT see two addresses, as the friend's line of 2 December 2026's trial
showed). A datagram from outside reaches the inside only through a public socket that sent to that exact
address and port before (port-restricted filtering), or through a mapping the router opened. --loss P: each datagram
through the NAT, either way, lost with P % (the mapping still made: the router saw it, the Internet lost it), seeded,
the same draw from one run to the next.

IPv6 (docs/MULTIPLAYER.md, "Step 4: IPv6"): a home router has no NAT in IPv6, only a stateful firewall, which filters
the same way (a datagram from outside passes only towards a socket that sent to its sender). On the loopback every
public socket shares ::1, so the firewall's outside port cannot be the inside one: it is another, which changes nothing
to what is tried (the reflection by the DHT's nodes tells it, as a NAT's), only to the port numbers in the log.

The router (--router PORT): SSDP at PORT, PCP and NAT-PMP at PORT + 1 (PCP also on [::1]:PORT + 1: IPv6's pinholes,
"mpgateway6=[::1]:PORT"), UPnP's HTTP (its device's description, then SOAP) at PORT + 2; rfpc's
"mpgateway=127.0.0.1:PORT" asks it. A mapping it opens is a public socket that forwards to the inside socket of that
internal port. On the loopback the inside sockets already have their own port numbers, so the public port of a PCP or
NAT-PMP mapping is another one (the protocols give it back); UPnP's AddPortMapping asks for the same number outside,
which cannot be on one address: without the NAT (--ctrl 0) the router alone answers UPnP for the protocol's test, the
mappings it lists as granted, nothing forwarded. --proto refuse refuses every mapping (UPnP's 718, NAT-PMP's and PCP's
"not authorised").

--proto userbox: the author's box as a trial of 1 December 2026 saw it: PCP answers NO_RESOURCES (8) to every request,
with or without a preferred port, in IPv4 and in IPv6; NAT-PMP does not answer; UPnP IGD v2 (WANIPConnection:2, with
WANIPv6FirewallControl:1) refuses AddPortMapping and AddAnyPortMapping with 501 Action Failed, and AddPinhole with 606
Action not authorized.

The public port (the rest of step 4): with the NAT, UPnP IGD v1 (--igd 1, the default) answers AddPortMapping as granted
while the public port it opens is another one (its table, GetSpecificPortMappingEntry, has no entry for the port asked:
a router whose public port differs from the one asked); --igd 2 describes WANIPConnection:2, refuses an AddPortMapping it
cannot give the same number for (718) and answers AddAnyPortMapping with the public port it opened (NewReservedPort).
--range LO-HI is a box whose public address is shared and forwards only those public ports: an AddPortMapping outside it
is refused with 501 Action Failed, a PCP request suggesting one outside it with NO_RESOURCES (8), AddAnyPortMapping and a
PCP request with no preference get one inside it (the router alone: that number; with the NAT, the public socket's).
"""
import argparse
import random
import select
import socket
import struct
import time

LO = '127.0.0.1'
LO6 = '::1'


def log(*a):
    print('%8.3f natsim:' % (time.time() - T0), *a, flush=True)


def fam_of(addr):
    return 6 if ':' in addr[0] else 4


def text(a):
    return ('[%s]:%d' if ':' in a[0] else '%s:%d') % (a[0], a[1])


class Nat:
    def __init__(self, ctrl, mode, v6, loss=0.0):
        self.mode = mode
        self.loss = loss
        self.rand = random.Random(ctrl)
        self.lost = 0
        self.ctrl = {4: socket.socket(socket.AF_INET, socket.SOCK_DGRAM)}
        self.ctrl[4].bind((LO, ctrl))
        if v6:
            s6 = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
            s6.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            s6.bind((LO6, ctrl))
            self.ctrl[6] = s6
        self.pub = {}        # key -> socket (key: (inside, family), or (inside, dest) when symmetric)
        self.inside_of = {}  # public socket -> inside addr (as the control socket of its family saw it)
        self.allowed = {}    # public socket -> set of outside (ip, port) it sent to
        self.forward = {}    # internal port -> public socket opened by the router (IPv4)
        self.sent = self.recv = self.dropped = 0

    def socks(self):
        return list(self.ctrl.values()) + list(self.inside_of.keys())

    def public_for(self, inside, dest):
        f = fam_of(dest)
        if f == 4 and inside[1] in self.forward:
            return self.forward[inside[1]]
        group = 0
        if self.mode == 'pool' and f == 4:
            group = sum(socket.inet_aton(dest[0])) + dest[1]
            group = (group ^ (group >> 3)) & 1
        key = (inside, f) if self.mode == 'cone' else (inside, f, group) if self.mode == 'pool' else (inside, dest)
        s = self.pub.get(key)
        if s is None:
            s = socket.socket(socket.AF_INET6 if f == 6 else socket.AF_INET, socket.SOCK_DGRAM)
            if f == 6:
                s.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            bound = False
            if self.mode == 'pool' and f == 4:
                # the other address's port, kept (a router of two addresses keeping its socket's port on both)
                other = self.pub.get((inside, f, 1 - group))
                if other is not None:
                    try:
                        s.bind(('127.0.0.2' if group else LO, other.getsockname()[1]))
                        bound = True
                    except OSError:
                        pass
                if not bound:
                    s.bind(('127.0.0.2' if group else LO, 0))
                    bound = True
            if not bound:
                s.bind((LO6 if f == 6 else LO, 0))
            self.pub[key] = s
            self.inside_of[s] = inside
            self.allowed[s] = set()
            log('%s %s -> public %s%s' % ('firewall (IPv6)' if f == 6 else 'mapping', text(inside[:2]), text(s.getsockname()[:2]),
                                          '' if self.mode == 'cone' else ' for %s' % text(dest)))
        return s

    def open_forward(self, internal):
        if internal in self.forward:
            return self.forward[internal].getsockname()[1]
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind((LO, 0))
        self.forward[internal] = s
        self.inside_of[s] = (LO, internal)
        self.allowed[s] = None  # a forward lets everyone in
        return s.getsockname()[1]

    def close_forward(self, internal):
        s = self.forward.pop(internal, None)
        if s:
            self.inside_of.pop(s, None)
            self.allowed.pop(s, None)
            s.close()

    def on(self, s):
        try:
            d, a = s.recvfrom(2048)
        except OSError:
            return  # Windows' ICMP "port unreachable" on a UDP socket (WSAECONNRESET): nothing to read
        a = a[:2]
        if s in self.ctrl.values():
            if len(d) < 7 or d[0] not in (4, 6):
                return
            n = 4 if d[0] == 4 else 16
            if len(d) < 3 + n:
                return
            ip = socket.inet_ntop(socket.AF_INET if n == 4 else socket.AF_INET6, d[1:1 + n])
            dest = (ip, struct.unpack('>H', d[1 + n:3 + n])[0])
            if not (dest[0].startswith('127.') or dest[0] == LO6) or (fam_of(dest) == 6 and 6 not in self.ctrl):
                self.dropped += 1
                return  # never outside the loopback
            p = self.public_for(a, dest)
            if self.allowed.get(p) is not None:
                self.allowed[p].add(dest)
            if self.loss and self.rand.random() * 100 < self.loss:
                self.lost += 1
                return
            p.sendto(d[3 + n:], dest)
            self.sent += 1
            return
        inside = self.inside_of.get(s)
        allow = self.allowed.get(s)
        if inside is None or (allow is not None and a not in allow):
            self.dropped += 1
            return
        if self.loss and self.rand.random() * 100 < self.loss:
            self.lost += 1
            return
        f = fam_of(a)
        pre = bytes([f]) + socket.inet_pton(socket.AF_INET6 if f == 6 else socket.AF_INET, a[0]) + struct.pack('>H', a[1])
        # back to the inside through the control port of the inside socket's family
        self.ctrl[fam_of(inside)].sendto(pre + d, inside)
        self.recv += 1


DESC = ('<?xml version="1.0"?>\r\n<root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>'
        '<device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType><friendlyName>natsim</friendlyName>'
        '<deviceList><device><deviceType>urn:schemas-upnp-org:device:WANDevice:1</deviceType><deviceList><device>'
        '<deviceType>urn:schemas-upnp-org:device:WANConnectionDevice:1</deviceType><serviceList>'
        '<service><serviceType>urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1</serviceType><controlURL>/ctl/CmnIfCfg</controlURL></service>'
        '<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId>'
        '<controlURL>/ctl/IPConn</controlURL><eventSubURL>/evt/IPConn</eventSubURL><SCPDURL>/WANIPCn.xml</SCPDURL></service>%s'
        '</serviceList></device></deviceList></device></deviceList></device></root>\r\n')
DESC6 = ('<service><serviceType>urn:schemas-upnp-org:service:WANIPv6FirewallControl:1</serviceType>'
         '<serviceId>urn:upnp-org:serviceId:WANIPv6Firewall1</serviceId><controlURL>/ctl/IP6FCtl</controlURL>'
         '<eventSubURL>/evt/IP6FCtl</eventSubURL><SCPDURL>/WANIP6FC.xml</SCPDURL></service>')


def soap(body):
    return ('<?xml version="1.0"?>\r\n<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>%s</s:Body></s:Envelope>\r\n' % body)


class Router:
    def __init__(self, port, proto, nat, igd=1, rng=None):
        self.proto = proto
        self.nat = nat
        self.igd = 2 if proto == 'userbox' else igd
        self.rng = rng       # (lo, hi): the public ports a shared address forwards, None any
        self.next_free = rng[0] if rng else 0
        self.ssdp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.ssdp.bind((LO, port))
        self.pmp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.pmp.bind((LO, port + 1))
        self.pmp6 = None
        try:
            self.pmp6 = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
            self.pmp6.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
            self.pmp6.bind((LO6, port + 1))
        except OSError:
            self.pmp6 = None
        self.http = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.http.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.http.bind((LO, port + 2))
        self.http.listen(4)
        self.http_port = port + 2
        self.conns = {}
        self.maps = {}  # (proto, internal port) -> external port
        self.pins = {}  # pinhole id -> internal port
        self.epoch = time.time()

    def socks(self):
        return [self.ssdp, self.pmp, self.http] + ([self.pmp6] if self.pmp6 else []) + list(self.conns.keys())

    def external_ip(self):
        return LO if self.nat else '198.51.100.23'

    def grant(self, internal, kind, any_port=False):
        if self.nat:
            ext = self.nat.open_forward(internal)
        elif any_port and self.rng:
            ext = self.next_free
            self.next_free += 1
        else:
            ext = internal
        self.maps[(kind, internal)] = ext
        log('%s: UDP %d opened -> public %d' % (kind, internal, ext))
        return ext

    def in_range(self, port):
        return not self.rng or self.rng[0] <= port <= self.rng[1]

    def fault(self, c, code, text_):
        r = soap('<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError '
                 'xmlns="urn:schemas-upnp-org:control-1-0"><errorCode>%d</errorCode><errorDescription>%s'
                 '</errorDescription></UPnPError></detail></s:Fault>' % (code, text_))
        c.sendall(('HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/xml\r\nContent-Length: %d\r\n\r\n%s' % (len(r), r)).encode())
        log('UPnP: refused (%d %s)' % (code, text_))

    def revoke(self, internal, kind):
        if self.maps.pop((kind, internal), None) is not None:
            if self.nat:
                self.nat.close_forward(internal)
            log('%s: UDP %d given back' % (kind, internal))

    def on(self, s):
        if s is self.ssdp:
            try:
                d, a = s.recvfrom(2048)
            except OSError:
                return
            if self.proto in ('none',) or b'M-SEARCH' not in d:
                return
            r = ('HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n'
                 'USN: uuid:natsim::urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\nEXT:\r\nSERVER: natsim UPnP/1.1\r\n'
                 'LOCATION: http://%s:%d/rootDesc.xml\r\n\r\n' % (LO, self.http_port))
            if self.proto in ('all', 'upnp', 'refuse', 'userbox'):
                s.sendto(r.encode(), a)
                log('SSDP answered %s:%d' % a[:2])
            return
        if s is self.pmp or s is self.pmp6:
            try:
                d, a = s.recvfrom(2048)
            except OSError:
                return
            self.on_pmp(s, d, a)
            return
        if s is self.http:
            c, _ = s.accept()
            c.setblocking(False)
            self.conns[c] = b''
            return
        try:
            d = s.recv(65536)
        except OSError:
            d = b''
        if not d:
            self.conns.pop(s, None)
            s.close()
            return
        self.conns[s] += d
        req = self.conns[s]
        if b'\r\n\r\n' not in req:
            return
        head, body = req.split(b'\r\n\r\n', 1)
        cl = 0
        for line in head.split(b'\r\n'):
            if line.lower().startswith(b'content-length:'):
                cl = int(line.split(b':', 1)[1])
        if len(body) < cl:
            return
        self.on_http(s, head.decode('latin-1'), body.decode('latin-1'))
        self.conns.pop(s, None)
        s.close()

    def on_http(self, c, head, body):
        line = head.split('\r\n')[0]
        if line.startswith('GET /rootDesc.xml'):
            # the description sent in chunks (a router's usual way), to try the chunked reader
            desc = DESC % (DESC6 if self.proto == 'userbox' else '')
            b = (desc.replace('WANIPConnection:1', 'WANIPConnection:2') if self.igd == 2 else desc).encode()
            parts = [b[:200], b[200:]]
            chunked = b''.join(b'%x\r\n' % len(p) + p + b'\r\n' for p in parts) + b'0\r\n\r\n'
            c.sendall(b'HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n' + chunked)
            log('UPnP: description sent')
            return
        action = ''
        for h in head.split('\r\n'):
            if h.lower().startswith('soapaction:'):
                action = h.split('#', 1)[-1].strip().strip('"')

        def tag(t):
            i = body.find('<%s>' % t)
            return body[i + len(t) + 2:body.find('</%s>' % t, i)] if i >= 0 else ''
        svc = 'urn:schemas-upnp-org:service:WANIPConnection:%d' % self.igd
        if self.proto == 'userbox' and action in ('AddPortMapping', 'AddAnyPortMapping'):
            log('UPnP: %s %s -> %s:%s asked' % (action, tag('NewExternalPort'), tag('NewInternalClient'), tag('NewInternalPort')))
            self.fault(c, 501, 'Action Failed')
            return
        if action == 'AddPinhole':
            log('UPnP: AddPinhole %s:%s (protocol %s, lease %s) asked' % (tag('InternalClient'), tag('InternalPort'), tag('Protocol'), tag('LeaseTime')))
            if self.proto in ('userbox', 'refuse'):
                self.fault(c, 606, 'Action not authorized')
                return
            pid = len(self.pins) + 1
            self.pins[pid] = tag('InternalPort')
            r = soap('<u:AddPinholeResponse xmlns:u="urn:schemas-upnp-org:service:WANIPv6FirewallControl:1"><UniqueID>%d</UniqueID>'
                     '</u:AddPinholeResponse>' % pid)
        elif action == 'DeletePinhole':
            self.pins.pop(int(tag('UniqueID') or 0), None)
            log('UPnP: DeletePinhole %s' % tag('UniqueID'))
            r = soap('<u:DeletePinholeResponse xmlns:u="urn:schemas-upnp-org:service:WANIPv6FirewallControl:1"></u:DeletePinholeResponse>')
        elif action == 'AddPortMapping':
            internal, want = int(tag('NewInternalPort') or 0), int(tag('NewExternalPort') or 0)
            renewal = any(k == ('UPnP', internal) and v == want for k, v in self.maps.items())
            if self.proto == 'refuse' or tag('NewProtocol') != 'UDP':
                self.fault(c, 718, 'ConflictInMappingEntry')
                return
            if not self.in_range(want):
                self.fault(c, 501, 'Action Failed')
                return
            if self.igd == 2 and self.nat and not renewal:
                # the same number outside cannot be given on the loopback: a v2 box says so
                self.fault(c, 718, 'ConflictInMappingEntry')
                return
            if not renewal:
                self.grant(internal, 'UPnP')
            log('UPnP: AddPortMapping %s -> %s:%s, lease %s, "%s"%s' % (want, tag('NewInternalClient'), internal, tag('NewLeaseDuration'),
                                                                        tag('NewPortMappingDescription'), ' (renewed)' if renewal else ''))
            r = soap('<u:AddPortMappingResponse xmlns:u="%s"></u:AddPortMappingResponse>' % svc)
        elif action == 'AddAnyPortMapping' and self.igd == 2:
            internal = int(tag('NewInternalPort') or 0)
            if self.proto == 'refuse' or tag('NewProtocol') != 'UDP':
                self.fault(c, 718, 'ConflictInMappingEntry')
                return
            ext = self.grant(internal, 'UPnP', any_port=True)
            log('UPnP: AddAnyPortMapping %s asked -> reserved %d -> %s:%d' % (tag('NewExternalPort'), ext, tag('NewInternalClient'), internal))
            r = soap('<u:AddAnyPortMappingResponse xmlns:u="%s"><NewReservedPort>%d</NewReservedPort></u:AddAnyPortMappingResponse>' % (svc, ext))
        elif action == 'GetSpecificPortMappingEntry':
            want = int(tag('NewExternalPort') or 0)
            hit = [k for k, v in self.maps.items() if k[0] == 'UPnP' and v == want]
            if not hit:
                self.fault(c, 714, 'NoSuchEntryInArray')
                return
            log('UPnP: GetSpecificPortMappingEntry %d -> %s:%d' % (want, LO, hit[0][1]))
            r = soap('<u:GetSpecificPortMappingEntryResponse xmlns:u="%s"><NewInternalPort>%d</NewInternalPort><NewInternalClient>%s'
                     '</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>Open-rFactor</NewPortMappingDescription>'
                     '<NewLeaseDuration>3600</NewLeaseDuration></u:GetSpecificPortMappingEntryResponse>' % (svc, hit[0][1], LO))
        elif action == 'GetExternalIPAddress':
            r = soap('<u:GetExternalIPAddressResponse xmlns:u="urn:schemas-upnp-org:service:WANIPConnection:1"><NewExternalIPAddress>%s'
                     '</NewExternalIPAddress></u:GetExternalIPAddressResponse>' % self.external_ip())
        elif action == 'DeletePortMapping':
            want = int(tag('NewExternalPort') or 0)
            for k, v in list(self.maps.items()):
                if k[0] == 'UPnP' and (v == want or k[1] == want):
                    self.revoke(k[1], 'UPnP')
            r = soap('<u:DeletePortMappingResponse xmlns:u="%s"></u:DeletePortMappingResponse>' % svc)
        else:
            c.sendall(b'HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n')
            return
        c.sendall(('HTTP/1.1 200 OK\r\nContent-Type: text/xml; charset="utf-8"\r\nContent-Length: %d\r\n\r\n%s' % (len(r), r)).encode())

    def on_pmp(self, s, d, a):
        if self.proto in ('none', 'upnp') or len(d) < 2:
            return
        epoch = int(time.time() - self.epoch)
        v6 = s is self.pmp6
        if d[0] == 2 and len(d) >= 60 and d[1] == 1:
            if self.proto == 'natpmp' and not v6:
                s.sendto(bytes([0, 128 + 1]) + struct.pack('>HI', 1, epoch), a)  # NAT-PMP's answer to an unknown version
                log('PCP asked: answered as NAT-PMP (unsupported version)')
                return
            life = struct.unpack('>I', d[4:8])[0]
            nonce, internal, suggested = d[24:36], struct.unpack('>H', d[40:42])[0], struct.unpack('>H', d[42:44])[0]
            result = 2 if self.proto == 'refuse' else 8 if self.proto == 'userbox' else 0
            if self.proto == 'userbox':
                log('PCP%s: UDP %d asked (suggested %d): NO_RESOURCES' % (' (IPv6)' if v6 else '', internal, suggested))
            if not result and life and suggested and not self.in_range(suggested) and ('PCP', internal) not in self.maps:
                result = 8  # NO_RESOURCES: the port suggested cannot be had here
                log('PCP: UDP %d suggested outside the range: NO_RESOURCES' % suggested)
            ext = 0
            if not result:
                if v6:
                    # IPv6: a pinhole, no translation (on the loopback nothing to open: the test's firewall is the NAT's)
                    ext = internal
                    log('PCP (IPv6): the pinhole of UDP %d opened' % internal)
                elif life:
                    ext = self.maps.get(('PCP', internal)) or self.grant(internal, 'PCP', any_port=not suggested or not self.in_range(suggested))
                else:
                    self.revoke(internal, 'PCP')
            out = bytes([2, 0x81, 0, result]) + struct.pack('>II', life, epoch) + bytes(12)
            out += nonce + bytes([17, 0, 0, 0]) + struct.pack('>HH', internal, ext)
            out += (d[8:24] if v6 else bytes(10) + b'\xff\xff' + socket.inet_aton(self.external_ip()))
            s.sendto(out, a)
            return
        if v6 or self.proto == 'userbox':
            return
        if d[0] == 0 and d[1] == 0:
            s.sendto(bytes([0, 128]) + struct.pack('>HI', 0, epoch) + socket.inet_aton(self.external_ip()), a)
            return
        if d[0] == 0 and d[1] in (1, 2) and len(d) >= 12:
            internal, _, life = struct.unpack('>HHI', d[4:12])
            result = 2 if self.proto == 'refuse' else 0
            ext = 0
            if not result:
                if life:
                    ext = self.grant(internal, 'NAT-PMP')
                else:
                    self.revoke(internal, 'NAT-PMP')
            s.sendto(bytes([0, 128 + d[1]]) + struct.pack('>HIHHI', result, epoch, internal, ext, life), a)


def main():
    global T0
    p = argparse.ArgumentParser()
    p.add_argument('--ctrl', type=int, default=0)
    p.add_argument('--mode', default='cone', choices=['cone', 'symmetric', 'pool'])
    p.add_argument('--router', type=int, default=0)
    p.add_argument('--proto', default='all', choices=['all', 'pcp', 'natpmp', 'upnp', 'none', 'refuse', 'userbox'])
    p.add_argument('--secs', type=float, default=300)
    p.add_argument('--igd', type=int, default=1, choices=[1, 2])
    p.add_argument('--range', default='')
    p.add_argument('--name', default='')
    p.add_argument('--no-v6', action='store_true', help='no IPv6 control port (an rfpc with IPv6 off)')
    p.add_argument('--loss', type=float, default=0.0, help='each datagram through the NAT lost with this per cent')
    a = p.parse_args()
    rng = tuple(int(x) for x in a.range.split('-')) if a.range else None
    T0 = time.time()
    nat = Nat(a.ctrl, a.mode, not a.no_v6, a.loss) if a.ctrl else None
    router = Router(a.router, a.proto, nat, a.igd, rng) if a.router else None
    log('%sNAT %s on control port %s%s; router %s (%s, IGD v%d%s)' % ('%s: ' % a.name if a.name else '', a.mode if nat else 'none', a.ctrl or '-',
                                                                   ' (127.0.0.1 and ::1)' if nat and 6 in nat.ctrl else '', a.router or '-',
                                                                   a.proto, router.igd if router else a.igd,
                                                                   ', public ports %d-%d' % rng if rng else ''))
    while time.time() - T0 < a.secs:
        socks = (nat.socks() if nat else []) + (router.socks() if router else [])
        r, _, _ = select.select(socks, [], [], 0.2)
        for s in r:
            if router and s in router.socks():
                router.on(s)
            elif nat:
                nat.on(s)
    if nat:
        log('NAT: %d datagrams out, %d in, %d dropped (no way open for them), %d lost (--loss)' % (nat.sent, nat.recv, nat.dropped, nat.lost))
    log('over')


T0 = 0.0
if __name__ == '__main__':
    main()
