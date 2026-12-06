# SPDX-License-Identifier: GPL-3.0-or-later
"""The PC version's build check (.github/workflows/build-pc.yml): rfpc.exe (and Open-rFactor.exe, where its sources are:
the working repository; the public one holds the engine alone) built from the repository alone, as
platforms/pc/build_pc.ps1 builds them, without any warning and without any file of the game.

    python -I tools/ci_pc.py pins                        the fixed version of the Vulkan SDK, as name=value lines
    python -I tools/ci_pc.py vulkan-sdk <dir>            the Vulkan SDK's files the build reads, into <dir>
    python -I tools/ci_pc.py build --vulkan-sdk <dir> [--rust-toolchain <rustup toolchain>]
                                                         configures, builds and checks (the toolchain: for
                                                         Open-rFactor.exe, needed where its sources are)

On Windows only, as the PC build itself: it builds programs it then runs (the launcher's tables, gen_ui_data; the
linker and dlltool relays cargo is given; Open-rFactor.exe --pack), so it is made on the machine it targets.

vulkan-sdk: LunarG's Vulkan SDK for Windows at the version the PC is built with (VULKAN_SDK_* below), its installer
checked by its size and by the SHA-256 LunarG publishes. The installer is not run: it carries one 7z archive per folder
of the SDK; those of Include and Bin are taken out of it and opened with 7-Zip. Only what the build reads is kept:
Include/vulkan and Include/vk_video (the Vulkan headers), Include/glslang (glslang's C interface, and the headers whose
notices go to licenses/) and Bin/glslang.dll (copied beside rfpc.exe), the same files as in an SDK installed at that
version. <dir>/vulkan-sdk.txt names them; while it is there and right, a second run does nothing.

build: configures build/pc/release as build_pc.ps1 does (Ninja, platforms/pc/cmake/zig-toolchain.cmake, Release, the
cargo it finds: PATH, else CARGO_HOME\\bin), with the window's Rust toolchain fixed (ORF_RUST_TOOLCHAIN), then runs
build_pc.ps1 itself: SDL3, zlib and FFmpeg fetched at their versions and checked by their SHA-256
(platforms/pc/CMakeLists.txt, cmake/ffmpeg.cmake), the window's crates of Cargo.lock (--locked), dist/Open-rFactor.exe
packed (where the launcher's sources are). Every line the configuration and the build print is read (build/pc/ci-build.log keeps them): a warning, of a
compiler, a linker, cargo, CMake or the script, fails the check as an error does. FFmpeg's configure writes its own two
notes (threads off, no pkg-config: as chosen) to its configure.log, not read. Then dist/rfpc/rfpc.exe must be there,
and with the launcher's sources dist/rfpc/Open-rFactor.exe and dist/Open-rFactor.exe too, with Car Tool's
(game/cartool.c) dist/rfpc/cartool.exe, with the dedicated server's (game/dedicated.c) dist/rfpc/dedicated.exe. In a build folder already built, only what is built
again is seen: the CI's is new (but for its caches, cargo's target folder and FFmpeg's configuration).
"""
import argparse
import hashlib
import mmap
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import zlib

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PC = os.path.join(HERE, "platforms", "pc")
BUILD = os.path.join(HERE, "build", "pc", "release")
LOG = os.path.join(HERE, "build", "pc", "ci-build.log")

# The Vulkan SDK the PC version is built with (VULKAN_SDK, platforms/pc/build_pc.ps1's default). Its installer's
# SHA-256 is the one LunarG publishes for it (sdk.lunarg.com/sdk/sha/<version>/windows/<file>.json).
VULKAN_SDK_VERSION = "1.4.363.1"
VULKAN_SDK_FILE = "vulkansdk-windows-X64-%s.exe" % VULKAN_SDK_VERSION
VULKAN_SDK_URL = "https://sdk.lunarg.com/sdk/download/%s/windows/%s" % (VULKAN_SDK_VERSION, VULKAN_SDK_FILE)
VULKAN_SDK_SIZE = 303066832
VULKAN_SDK_SHA256 = "c02932bd9a968b22d404536108adaacac908c081cd6b0113f5bfefc523dd0a6a"
# What the build reads of it (platforms/pc/CMakeLists.txt, platforms/pc/src/vulkan): folders of Include, files of Bin.
SDK_INCLUDE = ("vulkan", "vk_video", "glslang")
SDK_BIN = ("glslang.dll",)
SDK_NEEDED = ("Include/vulkan/vulkan.h", "Include/vulkan/vulkan_win32.h",
              "Include/glslang/Include/glslang_c_interface.h", "Bin/glslang.dll")
SDK_STAMP = "vulkan-sdk.txt"

SEVENZ_SIGNATURE = b"7z\xbc\xaf\x27\x1c"
# A warning as each tool prints it: "x.c:1:2: warning: ...", "ld.lld: warning:", "warning(link):", cargo's "warning:",
# "CMake Warning at f.cmake:3 (message):", "CMake Warning (dev) at", "CMake Deprecation Warning at", PowerShell's
# "WARNING: ...", "ninja: warning:".
WARNING_RE = re.compile(r"\bwarning(?:\s*\([^)]*\))?(?:\s+at\s[^:]*)?:", re.I)
ANSI_RE = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]")


def fail(msg):
    print("ci_pc: " + msg, flush=True)
    sys.exit(1)


def sdk_key():
    layout = hashlib.sha256(repr((SDK_INCLUDE, SDK_BIN)).encode()).hexdigest()[:8]
    return "%s-%s-%s" % (VULKAN_SDK_VERSION, VULKAN_SDK_SHA256[:12], layout)


def stamp_text():
    return ("LunarG Vulkan SDK %s for Windows, from %s (%d bytes, SHA-256 %s), taken out of its installer by "
            "tools/ci_pc.py without running it: Include/%s, Bin/%s.\nkey %s\n" %
            (VULKAN_SDK_VERSION, VULKAN_SDK_URL, VULKAN_SDK_SIZE, VULKAN_SDK_SHA256, ", Include/".join(SDK_INCLUDE),
             ", Bin/".join(SDK_BIN), sdk_key()))


def sdk_ready(d):
    try:
        with open(os.path.join(d, SDK_STAMP), encoding="utf-8") as f:
            if f.read() != stamp_text():
                return False
    except OSError:
        return False
    return all(os.path.isfile(os.path.join(d, p)) for p in SDK_NEEDED)


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def download(url, path, size, sha256):
    for attempt in range(3):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "ci_pc.py"})
            h = hashlib.sha256()
            n = 0
            with urllib.request.urlopen(req, timeout=60) as r, open(path, "wb") as f:
                for block in iter(lambda: r.read(1 << 20), b""):
                    f.write(block)
                    h.update(block)
                    n += len(block)
            if n != size or h.hexdigest() != sha256:
                fail("%s: %d bytes, SHA-256 %s; expected %d bytes, %s" % (url, n, h.hexdigest(), size, sha256))
            return
        except OSError as e:
            print("ci_pc: %s: %s (attempt %d of 3)" % (url, e, attempt + 1), flush=True)
            time.sleep(5 * (attempt + 1))
    fail("%s could not be downloaded" % url)


def sevenz_spans(path):
    """The 7z archives a file carries one after the other: (start, end) of each, its start header's CRC checked."""
    spans = []
    with open(path, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        at = m.find(SEVENZ_SIGNATURE)
        while at >= 0:
            head = m[at:at + 32]
            if len(head) == 32 and zlib.crc32(head[12:32]) == struct.unpack_from("<I", head, 8)[0]:
                next_offset, next_size = struct.unpack_from("<QQ", head, 12)
                end = at + 32 + next_offset + next_size
                if end <= len(m):
                    spans.append((at, end))
                    at = m.find(SEVENZ_SIGNATURE, end)
                    continue
            at = m.find(SEVENZ_SIGNATURE, at + 1)
    return spans


def copy_span(src, start, end, dst):
    with open(src, "rb") as f, open(dst, "wb") as o:
        f.seek(start)
        left = end - start
        while left:
            block = f.read(min(left, 1 << 20))
            if not block:
                fail("%s ends inside an archive" % src)
            o.write(block)
            left -= len(block)


def seven_zip():
    exe = shutil.which("7z")
    if not exe:
        for base in (os.environ.get("ProgramFiles", ""), os.environ.get("ProgramW6432", "")):
            cand = os.path.join(base, "7-Zip", "7z.exe")
            if base and os.path.isfile(cand):
                exe = cand
                break
    if not exe:
        fail("7-Zip (7z.exe) not found: it opens the SDK installer's archives")
    return exe


def sevenz_paths(sz, archive):
    r = subprocess.run([sz, "l", "-slt", "-ba", archive], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        return set()
    out = r.stdout.decode("utf-8", errors="replace")
    return {line[7:].strip().replace("\\", "/") for line in out.splitlines() if line.startswith("Path = ")}


def vulkan_sdk(a):
    dest = os.path.abspath(a.dir)
    if sdk_ready(dest):
        print("ci_pc: the Vulkan SDK's files are in %s (%s)" % (dest, sdk_key()))
        return 0
    sz = seven_zip()
    parent = os.path.dirname(dest)
    os.makedirs(parent, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="vulkan_sdk_", dir=parent)
    try:
        installer = os.path.join(tmp, VULKAN_SDK_FILE)
        print("ci_pc: downloading %s (%d bytes)" % (VULKAN_SDK_URL, VULKAN_SDK_SIZE), flush=True)
        t0 = time.time()
        download(VULKAN_SDK_URL, installer, VULKAN_SDK_SIZE, VULKAN_SDK_SHA256)
        print("ci_pc: %s checked (SHA-256 %s), %.0f s" % (VULKAN_SDK_FILE, VULKAN_SDK_SHA256, time.time() - t0),
              flush=True)
        out = os.path.join(tmp, "sdk")
        want_inc = "Include/vulkan/vulkan.h"
        want_bin = "Bin/" + SDK_BIN[0]
        found_inc = found_bin = False
        for i, (start, end) in enumerate(sevenz_spans(installer)):
            part = os.path.join(tmp, "part%d.7z" % i)
            copy_span(installer, start, end, part)
            paths = sevenz_paths(sz, part)
            members = []
            if not found_inc and want_inc in paths:
                members += ["Include\\" + d for d in SDK_INCLUDE]
                found_inc = True
            if not found_bin and want_bin in paths:
                members += ["Bin\\" + f for f in SDK_BIN]
                found_bin = True
            if members:
                r = subprocess.run([sz, "x", "-y", "-bso0", "-bsp0", "-o" + out, part] + members)
                if r.returncode != 0:
                    fail("7-Zip could not extract %s from the installer's archive %d" % (", ".join(members), i))
            os.remove(part)
            if found_inc and found_bin:
                break
        if not (found_inc and found_bin):
            fail("%s: no archive holds %s and %s" % (VULKAN_SDK_FILE, want_inc, want_bin))
        os.remove(installer)
        for p in SDK_NEEDED:
            if not os.path.isfile(os.path.join(out, p)):
                fail("%s is missing from the SDK's archives" % p)
        # The headers' version is the SDK's third number (1.4.363.1: VK_HEADER_VERSION 363).
        with open(os.path.join(out, "Include", "vulkan", "vulkan_core.h"), encoding="utf-8", errors="replace") as f:
            m = re.search(r"#define VK_HEADER_VERSION (\d+)", f.read())
        if not m or m.group(1) != VULKAN_SDK_VERSION.split(".")[2]:
            fail("the Vulkan headers taken out are not those of the SDK %s" % VULKAN_SDK_VERSION)
        with open(os.path.join(out, SDK_STAMP), "w", encoding="utf-8", newline="\n") as f:
            f.write(stamp_text())
        if os.path.exists(dest):
            shutil.rmtree(dest)
        os.replace(out, dest)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    files = sum(len(fs) for _, _, fs in os.walk(dest))
    print("ci_pc: the Vulkan SDK's files are in %s: %d files, Vulkan headers %s, glslang.dll SHA-256 %s" %
          (dest, files, VULKAN_SDK_VERSION.split(".")[2], sha256_of(os.path.join(dest, "Bin", "glslang.dll"))))
    return 0


def find_cargo():
    """cargo as build_pc.ps1 finds it: in PATH, else CARGO_HOME\\bin."""
    for d in os.environ.get("PATH", "").split(os.pathsep):
        p = os.path.join(d.strip('"'), "cargo.exe")
        if d and os.path.isfile(p):
            return p
    home = os.environ.get("CARGO_HOME")
    if home and os.path.isfile(os.path.join(home, "bin", "cargo.exe")):
        return os.path.join(home, "bin", "cargo.exe")
    return None


def first_line(cmd, env=None):
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    except OSError as e:
        return "(%s)" % e
    lines = r.stdout.decode("utf-8", errors="replace").strip().splitlines()
    return lines[0] if lines else "(nothing)"


def annotate(kind, text):
    if os.environ.get("GITHUB_ACTIONS") == "true":
        text = text.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
        print("::%s title=PC build::%s" % (kind, text), flush=True)


def run_logged(cmd, env, log, warnings):
    """Runs cmd, its output printed as it comes and kept in log; the warning lines are added to warnings."""
    log.write(b"\n$ " + " ".join(cmd).encode("utf-8") + b"\n")
    p = subprocess.Popen(cmd, cwd=HERE, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    for raw in p.stdout:
        sys.stdout.buffer.write(raw)
        sys.stdout.buffer.flush()
        log.write(raw)
        line = ANSI_RE.sub(b"", raw).decode("utf-8", errors="replace").rstrip()
        if WARNING_RE.search(line):
            warnings.append(line)
    return p.wait()


def build(a):
    if os.name != "nt":
        fail("the PC version is built on Windows: its build runs programs it makes (docs/CONTRIBUTING.md, "
             "\"The checks GitHub runs\")")
    sdk = os.path.abspath(a.vulkan_sdk)
    for p in SDK_NEEDED:
        if not os.path.isfile(os.path.join(sdk, p)):
            fail("%s not found in %s (python -I tools/ci_pc.py vulkan-sdk %s)" % (p, sdk, a.vulkan_sdk))
    r = subprocess.run([sys.executable, "-c",
                        "import ziglang, os; print(os.path.join(os.path.dirname(ziglang.__file__), 'zig.exe'))"],
                       stdout=subprocess.PIPE)
    zig = r.stdout.decode().strip()
    if r.returncode != 0 or not os.path.isfile(zig):
        fail("zig not found: python -m pip install ziglang==0.16.0")
    cmake = shutil.which("cmake")
    ninja = shutil.which("ninja")
    powershell = shutil.which("powershell")
    launcher = os.path.isfile(os.path.join(PC, "launcher", "launcher.cmake"))
    cargo = find_cargo() if launcher else None
    need = [("cmake", cmake), ("ninja", ninja), ("powershell", powershell)] + ([("cargo", cargo)] if launcher else [])
    for name, exe in need:
        if not exe:
            fail("%s not found" % name)
    if launcher and not a.rust_toolchain:
        fail("--rust-toolchain: the launcher's sources are here, Open-rFactor.exe needs its Rust toolchain")
    versions = [
        ("zig", first_line([zig, "version"])),
        ("CMake", first_line([cmake, "--version"])),
        ("Ninja", first_line([ninja, "--version"])),
    ]
    if launcher:
        renv = dict(os.environ, RUSTUP_TOOLCHAIN=a.rust_toolchain)
        rustc = os.path.join(os.path.dirname(cargo), "rustc.exe")
        if subprocess.run([cargo, "--version"], env=renv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
            fail("the Rust toolchain %s is not installed (rustup toolchain install %s --profile minimal)" %
                 (a.rust_toolchain, a.rust_toolchain))
        versions += [("rustc", first_line([rustc, "--version"], renv)), ("cargo", first_line([cargo, "--version"], renv))]
    versions.append(("Vulkan SDK", VULKAN_SDK_VERSION if sdk_ready(sdk) else sdk))
    for name, v in versions:
        print("ci_pc: %-10s %s" % (name, v))
    if os.path.isfile(os.path.join(BUILD, "build.ninja")):
        print("ci_pc: %s was already configured: only what is built again is checked for warnings" % BUILD)

    env = dict(os.environ, VULKAN_SDK=sdk, RFPC_ZIG=zig)
    os.makedirs(os.path.dirname(LOG), exist_ok=True)
    warnings = []
    times = []
    with open(LOG, "wb") as log:
        # build_pc.ps1's configuration, and the window's toolchain fixed: build_pc.ps1 then finds the folder configured
        # with its cargo and builds it (a configuration it would make again keeps ORF_RUST_TOOLCHAIN, a cache entry).
        # (The toolchain file only for a new folder: CMake reads it once and warns that it is unused after.)
        configure = [cmake, "-G", "Ninja", "-S", PC, "-B", BUILD, "-DCMAKE_BUILD_TYPE=Release"]
        if launcher:
            configure += ["-DORF_CARGO=" + cargo, "-DORF_RUST_TOOLCHAIN=" + a.rust_toolchain]
        if not os.path.isfile(os.path.join(BUILD, "CMakeCache.txt")):
            configure.append("-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(PC, "cmake", "zig-toolchain.cmake"))
        t0 = time.time()
        rc = run_logged(configure, env, log, warnings)
        times.append(("configuration", time.time() - t0))
        if rc != 0:
            annotate("error", "the configuration failed (%d)" % rc)
            fail("the configuration failed (%d): %s" % (rc, LOG))
        t0 = time.time()
        # (-ExecutionPolicy Bypass for this process only: a Windows machine left as installed runs no script file)
        script = [powershell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", os.path.join(PC, "build_pc.ps1")]
        rc = run_logged(script, env, log, warnings)
        times.append(("build_pc.ps1", time.time() - t0))
    for name, secs in times:
        print("ci_pc: %s: %d min %02d s" % (name, secs // 60, secs % 60))
    if rc != 0:
        annotate("error", "build_pc.ps1 failed (%d)" % rc)
        fail("build_pc.ps1 failed (%d): %s" % (rc, LOG))

    bad = 0
    outputs = []
    cartool = os.path.isfile(os.path.join(HERE, "game", "cartool.c"))
    dedicated = os.path.isfile(os.path.join(HERE, "game", "dedicated.c"))
    for rel in (("dist/rfpc/rfpc.exe",) + (("dist/rfpc/Open-rFactor.exe", "dist/Open-rFactor.exe") if launcher else ()) +
                (("dist/rfpc/cartool.exe",) if cartool else ()) + (("dist/rfpc/dedicated.exe",) if dedicated else ())):
        p = os.path.join(HERE, rel)
        if os.path.isfile(p):
            outputs.append((rel, os.path.getsize(p), sha256_of(p)))
            print("ci_pc: %s, %d bytes, SHA-256 %s" % outputs[-1])
        else:
            print("ci_pc: %s was not made" % rel)
            annotate("error", "%s was not made" % rel)
            bad += 1
    for w in warnings[:50]:
        annotate("error", "warning: " + w)
    print("ci_pc: %d warning(s)%s" % (len(warnings), "".join("\n  " + w for w in warnings[:50])))
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as f:
            f.write("### PC build\n\n| | |\n|---|---|\n")
            for name, v in versions:
                f.write("| %s | %s |\n" % (name, v.replace("|", "\\|")))
            for name, secs in times:
                f.write("| %s | %d min %02d s |\n" % (name, secs // 60, secs % 60))
            f.write("| warnings | %d |\n" % len(warnings))
            for rel, size, digest in outputs:
                f.write("| `%s` | %.1f MiB, SHA-256 `%s` |\n" % (rel, size / 1048576.0, digest))
            f.write("\n")
    return 1 if warnings or bad else 0


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("pins", help="the Vulkan SDK's version and its cache key, as name=value lines")
    s = sub.add_parser("vulkan-sdk", help="the Vulkan SDK's files the build reads, into DIR")
    s.add_argument("dir")
    b = sub.add_parser("build", help="configure, build with build_pc.ps1, check")
    b.add_argument("--vulkan-sdk", required=True, help="the folder vulkan-sdk filled (or an installed SDK)")
    b.add_argument("--rust-toolchain", default="",
                   help="the rustup toolchain of the launcher's window (x86_64-pc-windows-gnullvm), where its sources are")
    a = p.parse_args(argv[1:])
    if a.cmd == "pins":
        print("vulkan_sdk=%s" % VULKAN_SDK_VERSION)
        print("vulkan_sdk_key=%s" % sdk_key())
        return 0
    if a.cmd == "vulkan-sdk":
        return vulkan_sdk(a)
    return build(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
