# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the local DHT of the Internet list's tests (tools/netdht/dhtlab.c with game/netdht.c), without any file of the
game; Windows (Winsock).

    python -I tools/netdht/build.py [--out DIR]

Then, for example: dhtlab --nodes 60 --base 47100 --delay 20-150 --secs 300 (docs/MULTIPLAYER.md, step 4; the manual's
"The Internet list (step 4)", "How the Internet list was tried"). Everything stays on 127.0.0.1.
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
GAME = os.path.join(REPO, "game")


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--out", default=os.path.join(REPO, "build", "netdht"))
    a = p.parse_args(argv[1:])
    os.makedirs(a.out, exist_ok=True)
    exe = os.path.join(a.out, "dhtlab.exe")
    cmd = [sys.executable, "-m", "ziglang", "cc", "-std=gnu11", "-Wall", "-O1", "-g", "-I" + GAME, os.path.join(HERE, "dhtlab.c"),
           os.path.join(GAME, "netdht.c"), os.path.join(GAME, "nethash.c"),
           os.path.join(GAME, "third_party", "monocypher", "monocypher.c"), os.path.join(GAME, "third_party", "monocypher", "monocypher-ed25519.c"),
           "-lws2_32", "-lbcrypt", "-o", exe]
    print(" ".join(cmd))
    return subprocess.call(cmd)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
