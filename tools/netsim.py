# SPDX-License-Identifier: GPL-3.0-or-later
"""The multiplayer's loss and latency simulator (docs/MULTIPLAYER.md, "How every step is tried"): a UDP relay on the
loopback between the clients and a server, which delays, drops, duplicates and reorders the datagrams each way.

    python -I tools/netsim.py --listen 34500 --server 34397 [--latency MS] [--jitter MS] [--loss P] [--dup P]
                              [--reorder P] [--alter P] [--alter-kind manifest|data|svm|svm+data] [--rate KBIT]
                              [--queue MS] [--rate-from S] [--rate-until S] [--seconds S] [--seed N]

A client joins 127.0.0.1:<listen>; each client address gets its own socket towards the server, so the server sees one
address per client. --latency is the round trip added (half of it each way), --jitter the most each datagram's delay
moves either way, --loss / --dup / --reorder the probability (0..1) a datagram is dropped, sent twice, or held 10 to
40 ms more; --alter the probability a FILES message from the server (the downloads' manifest, --alter-kind manifest)
or a segment of a file's bytes (the downloads' flow, FDATA: --alter-kind data) has one byte of its content changed on
the way (the client must refuse it); --alter-kind svm: a setup's
part (SVM: the vote page's Setup, the server's fixed setup) changed so, either way (its receiver must refuse it);
--alter-kind svm+data: both the setups' parts and the files' bytes (one run for both refusals). --rate: a line of that
many kbit/s from the server to the clients (a home line's upload), its datagrams queued in order behind each other, a
queue of at most --queue ms (default 100; a datagram that finds it full is dropped, as a router's): the queue a
download builds and the delay it adds to the cars' messages; --rate-from / --rate-until: the line held so only between
these seconds of the run (a home line busy for a while, then free: the modern network's rate drops, then comes back).
Only the loopback is used (127.0.0.1): nothing leaves the
machine. Ends after --seconds (0: never) with one line of counts each way (and the queue's largest delay).
"""
import argparse
import ctypes
import heapq
import random
import select
import socket
import sys
import time

LOOP = "127.0.0.1"


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--listen", type=int, required=True)
    p.add_argument("--server", type=int, required=True)
    p.add_argument("--latency", type=float, default=0.0, help="round trip added, ms")
    p.add_argument("--jitter", type=float, default=0.0, help="ms")
    p.add_argument("--loss", type=float, default=0.0)
    p.add_argument("--dup", type=float, default=0.0)
    p.add_argument("--reorder", type=float, default=0.0)
    p.add_argument("--alter", type=float, default=0.0, help="a FILES message's byte changed, server to client")
    p.add_argument("--alter-kind", choices=["manifest", "data", "svm", "svm+data"], default="data")
    p.add_argument("--rate", type=float, default=0.0, help="kbit/s from the server to the clients (0: none)")
    p.add_argument("--queue", type=float, default=100.0, help="ms, the --rate line's queue")
    p.add_argument("--rate-from", type=float, default=0.0, help="s of the run before the --rate line holds")
    p.add_argument("--rate-until", type=float, default=0.0, help="s of the run after which the line is free again (0: never)")
    p.add_argument("--seconds", type=float, default=0.0)
    p.add_argument("--seed", type=int, default=1)
    a = p.parse_args(argv[1:])
    rng = random.Random(a.seed)
    if sys.platform == "win32":
        # (Windows' timer at 1 ms: select's waits and the delays as asked, not in steps of 15.6 ms)
        ctypes.windll.winmm.timeBeginPeriod(1)
    front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    front.bind((LOOP, a.listen))
    front.setblocking(False)
    front.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
    server = (LOOP, a.server)
    ups = {}       # client address -> its socket towards the server
    back = {}      # that socket -> the client address
    queue = []     # (time, order, socket, data, destination)
    order = 0
    count = {"up": [0, 0, 0, 0], "down": [0, 0, 0, 0]}  # received, dropped, duplicated, altered
    one_way = a.latency / 2000.0
    line_free = [0.0]   # the --rate line: when its last datagram has left
    line_drop = [0]
    line_most = [0.0]
    t_end = time.time() + a.seconds if a.seconds > 0 else None
    t_start = time.time()
    line_said = [0]

    def line_on(t):
        # (the --rate line between --rate-from and --rate-until; each change said once)
        on = a.rate > 0 and t - t_start >= a.rate_from and (a.rate_until <= 0 or t - t_start < a.rate_until)
        state = 1 if on else (2 if line_said[0] else 0)
        if state != line_said[0]:
            print("netsim: %.1f s: the line from the server %s" % (t - t_start, "held to %g kbit/s" % a.rate if on else "free"), flush=True)
            line_said[0] = state
        return on

    def schedule(sock, data, dest, way):
        nonlocal order
        count[way][0] += 1
        if rng.random() < a.loss:
            count[way][1] += 1
            return
        # The port's header is 24 bytes, its type at byte 6. A manifest: FILES (17), the payload's kind at byte 24 (3): one
        # byte of the content after the kind, the item and the file's index changed. A file's bytes: FDATA (20), the
        # segment's bytes after its 21 bytes of framing, from byte 45.
        manifest = a.alter_kind == "manifest" and len(data) > 40 and data[6] == 17 and data[24] == 3
        fdata = a.alter_kind in ("data", "svm+data") and len(data) > 45 and data[6] == 20
        # (19: SVM, a setup's part: its text starts after its 11 bytes of framing and 32 of SHA-256, 67 from the start)
        svm = a.alter_kind in ("svm", "svm+data") and len(data) > 67 and data[6] == 19
        if a.alter > 0 and (svm or (way == "down" and (manifest or fdata))) and rng.random() < a.alter:
            b = bytearray(data)
            i = rng.randrange(67 if svm else 45 if fdata else 30, len(b))
            b[i] ^= 1 << rng.randrange(8)
            data = bytes(b)
            count[way][3] += 1
        copies = 2 if rng.random() < a.dup else 1
        if copies == 2:
            count[way][2] += 1
        for _ in range(copies):
            d = one_way + (rng.uniform(-a.jitter, a.jitter) / 1000.0 if a.jitter > 0 else 0)
            if rng.random() < a.reorder:
                d += rng.uniform(0.010, 0.040)
            t = time.time()
            if way == "down" and line_on(t):
                # the line: each datagram (with its 28 bytes of IP and UDP) after the one before, the queue bounded
                start = max(t, line_free[0])
                if start - t > a.queue / 1000.0:
                    line_drop[0] += 1
                    continue
                line_free[0] = start + (len(data) + 28) * 8.0 / (a.rate * 1000.0)
                line_most[0] = max(line_most[0], line_free[0] - t)
                t = line_free[0]
            order += 1
            heapq.heappush(queue, (t + max(0.0, d), order, sock, data, dest))

    print("netsim: 127.0.0.1:%d -> 127.0.0.1:%d, round trip +%g ms (jitter %g), loss %g, duplicates %g, reorder %g"
          % (a.listen, a.server, a.latency, a.jitter, a.loss, a.dup, a.reorder), flush=True)
    if a.rate > 0:
        print("netsim: the line from the server: %g kbit/s, a queue of %g ms" % (a.rate, a.queue), flush=True)
    if a.alter > 0:
        what = {"svm": "a setup's part (SVM), either way", "svm+data": "a setup's part (SVM), either way, and a FILES data message"
                " from the server"}.get(a.alter_kind, "a FILES %s message from the server" % a.alter_kind)
        print("netsim: %s altered with probability %g" % (what, a.alter), flush=True)
    while t_end is None or time.time() < t_end:
        now = time.time()
        while queue and queue[0][0] <= now:
            _, _, sock, data, dest = heapq.heappop(queue)
            try:
                sock.sendto(data, dest)
            except OSError:
                pass
        timeout = 0.002 if queue else 0.05
        r, _, _ = select.select([front] + list(back.keys()), [], [], timeout)
        for s in r:
            # (every datagram waiting, 512 at most: a fast stream is not held to one datagram per wait)
            for _ in range(512):
                try:
                    data, src = s.recvfrom(2048)
                except OSError:
                    break
                if s is front:
                    up = ups.get(src)
                    if up is None:
                        up = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                        up.bind((LOOP, 0))
                        up.setblocking(False)
                        up.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
                        ups[src] = up
                        back[up] = src
                    schedule(up, data, server, "up")
                else:
                    schedule(front, data, back[s], "down")
    print("netsim: up %d datagrams (%d dropped, %d doubled, %d altered), down %d (%d dropped, %d doubled, %d altered)"
          % (count["up"][0], count["up"][1], count["up"][2], count["up"][3], count["down"][0], count["down"][1], count["down"][2],
             count["down"][3]),
          flush=True)
    if a.rate > 0:
        print("netsim: the line's queue: %d datagrams dropped full, its largest delay %.0f ms" % (line_drop[0], line_most[0] * 1000.0),
              flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
