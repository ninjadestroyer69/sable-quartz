# SPDX-License-Identifier: GPL-3.0-or-later
"""The PC smoke test: one headless run of rfpc.exe on a fresh copy of a profile, its log kept.

    python -I tools/smoke.py --exe dist/rfpc/rfpc.exe --userdata <frozen UserData> --log <out.txt> [options]

Options:
  --root DIR       the rFactor 1 installation (read only); default: RFACTOR_ROOT, else rfpc's own rule (the folder
                   above rfpc.exe that holds UIData/UI.OSC)
  --userdata DIR   the UserData folder copied into the run folder before the run (a frozen copy of your profile:
                   keep the same one for the reference and for your change); default: <root>/UserData
  --workers N      added to the autotest words as "workers=N" (0 and 2 must give the same simulation lines)
  --words TEXT     the autotest words (default: the smoke's own, below)
  --frames N       --QuitAfter (default 20000)
  --run DIR        the run folder (default: build/smoke/run next to this repository); emptied first
  --log FILE       where the run's log.txt is copied

The run folder gets a copy of the profile and an autotest.txt (the sound is then at TestVolume 2 % at most); the game's
installation is only read. Compare two logs with tools/simlog_diff.py: the "sim" lines must be identical byte for byte.
docs/CONTRIBUTING.md, "Required checks".
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

# rfm=: the series named, whatever the installation holds. Without it a series the profile has not met yet (one not
# in its KnownRFMs.ini, a mod installed since the profile was frozen) becomes the current one at the menu's start, as
# in the game, and the smoke would race another field.
SMOKE_WORDS = "race drive log track=Brianza_JR walldrive simlog steps=1 nopad rfm=OWChallenge06.rfm"


def main(argv):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description="One headless smoke run of rfpc.exe.")
    p.add_argument("--exe", required=True)
    p.add_argument("--root", default=os.environ.get("RFACTOR_ROOT", ""))
    p.add_argument("--userdata", default="")
    p.add_argument("--workers", type=int, default=None)
    p.add_argument("--words", default=SMOKE_WORDS)
    p.add_argument("--frames", type=int, default=20000)
    p.add_argument("--run", default=os.path.join(here, "build", "smoke", "run"))
    p.add_argument("--log", required=True)
    a = p.parse_args(argv[1:])

    userdata = a.userdata or (os.path.join(a.root, "UserData") if a.root else "")
    if not userdata or not os.path.isdir(userdata):
        print("smoke: no UserData folder to copy (--userdata, or --root / RFACTOR_ROOT)", file=sys.stderr)
        return 2
    run = os.path.abspath(a.run)
    if os.path.isdir(run):
        shutil.rmtree(run)
    os.makedirs(run)
    shutil.copytree(userdata, os.path.join(run, "UserData"))
    words = a.words + ("" if a.workers is None else " workers=%d" % a.workers)
    with open(os.path.join(run, "autotest.txt"), "w", newline="\n") as f:
        f.write(words + "\n")

    cmd = [os.path.abspath(a.exe), "--Headless", "1", "--QuitAfter", str(a.frames), "--TestVolume", "2", "--run", run]
    if a.root:
        cmd += ["--root", os.path.abspath(a.root)]
    start = time.time()
    code = subprocess.call(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        os.remove(os.path.join(run, "autotest.txt"))
    except OSError:
        pass
    log = os.path.join(run, "log.txt")
    if not os.path.isfile(log):
        print("smoke: no log.txt (exit code %d)" % code, file=sys.stderr)
        return 1
    os.makedirs(os.path.dirname(os.path.abspath(a.log)), exist_ok=True)
    shutil.copyfile(log, a.log)
    print("smoke: %s, exit code %d, %.0f s, log %s" % (words, code, time.time() - start, a.log))
    return 0 if code == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
