# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds and runs the multiplayer's fuzz targets (tools/netfuzz/netfuzz.c), without any file of the game.

    python -I tools/netfuzz/build.py [--out DIR] [--run SECONDS] [--seed N] [--libfuzzer]

Standalone (default): zig cc (python -m ziglang) with UndefinedBehaviorSanitizer (-fsanitize=undefined: out-of-bounds
indexing of fixed arrays, overflows, misaligned and null accesses stop the run), the input copied to the end of a page
whose next page is unreadable (a read past the input stops the run). zig's toolchain has no AddressSanitizer runtime and
no libFuzzer for Windows; on Linux, --libfuzzer builds with clang -fsanitize=fuzzer,address,undefined and runs libFuzzer
for --run seconds (the CI's way, .github/workflows/build-check.yml). Exit code 0: the self-test passed and no input
faulted.
"""
import argparse
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
GAME = os.path.join(REPO, "game")
SOURCES = [os.path.join(HERE, "netfuzz.c"), os.path.join(HERE, "netstubs.c")] + [
    os.path.join(GAME, f) for f in ("netproto.c", "netzip.c", "netrel.c", "netflow.c", "nethash.c", "netauth.c", "netdht.c", "netgate.c", "netsvm.c", "netcheat.c", "netrpwin.c",
                                    "third_party/monocypher/monocypher.c", "third_party/monocypher/monocypher-ed25519.c")]


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--out", default=os.path.join(REPO, "build", "netfuzz"))
    p.add_argument("--run", type=float, default=0, help="seconds of fuzzing after the self-test (0: the self-test only)")
    p.add_argument("--seed", type=int, default=None)
    p.add_argument("--libfuzzer", action="store_true", help="clang with libFuzzer, AddressSanitizer and UBSan (Linux)")
    a = p.parse_args(argv[1:])
    os.makedirs(a.out, exist_ok=True)
    flags = ["-std=gnu11", "-Wall", "-O1", "-g", "-I" + GAME]
    if a.libfuzzer:
        clang = shutil.which("clang")
        if not clang:
            print("netfuzz: clang not found")
            return 2
        exe = os.path.join(a.out, "netfuzz_lf")
        cmd = [clang] + flags + ["-DNETFUZZ_LIBFUZZER", "-fsanitize=fuzzer,address,undefined",
                                 "-fno-sanitize-recover=all"] + SOURCES + ["-o", exe]
        print(" ".join(cmd))
        if subprocess.call(cmd) != 0:
            return 1
        corpus = os.path.join(a.out, "corpus")
        os.makedirs(corpus, exist_ok=True)
        run = [exe, corpus, "-max_len=9000", "-max_total_time=%d" % int(a.run or 60)]
        if a.seed is not None:
            run.append("-seed=%d" % a.seed)
        return subprocess.call(run)
    exe = os.path.join(a.out, "netfuzz.exe" if os.name == "nt" else "netfuzz")
    cmd = [sys.executable, "-m", "ziglang", "cc"] + flags + ["-fsanitize=undefined"] + SOURCES + ["-o", exe]
    print(" ".join(cmd))
    if subprocess.call(cmd) != 0:
        return 1
    if a.run > 0:
        args = [exe, "run", str(a.run)] + ([str(a.seed)] if a.seed is not None else [])
    else:
        args = [exe, "selftest"]
    return subprocess.call(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
