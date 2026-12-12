#!/usr/bin/env python3
"""Checks the accepted links that slopld-fuzz saved (tests/slopcc/ld-fuzz.c, 14h).

For every WORKDIR/accepted/N/ (generated objects, maybe an archive, the output and
its map): every relocation of every linked input section must hold the psABI value
computed from the output's symbols and the map's section addresses, and the input
bytes must be copied unchanged around the fields (the model of slopld-diff,
tests/slopcc/ld_diff.py); the segments must follow README §10 (check_layout); readelf
must read the output without a warning; and the ELF audit must pass on it.
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import elfread  # noqa: E402
import ld_diff  # noqa: E402
import linkmap  # noqa: E402

MIN_SAVED = 100


def main():
    work = sys.argv[1]
    base = os.path.join(work, "accepted")
    dirs = sorted((d for d in os.listdir(base) if os.path.isfile(os.path.join(base, d, "out"))),
                  key=int)
    if len(dirs) < MIN_SAVED:
        raise SystemExit("slopld-fuzz-check: FAIL: only %d accepted links saved, expected at "
                         "least %d" % (len(dirs), MIN_SAVED))
    stats = {"exact": 0, "by_content": 0, "unverifiable": 0, "bytes": 0}
    bad = 0
    for d in dirs:
        path = os.path.join(base, d)
        out = os.path.join(path, "out")
        with open(out, "rb") as f:
            b = elfread.Elf(f.read(), out)
        with open(os.path.join(path, "wraps"), encoding="utf-8") as f:
            wraps = f.read().split()
        lmap = linkmap.parse(out + ".map")
        problems = ld_diff.check_model(b, lmap, ld_diff.Objects(path), wraps, False, stats)
        problems += ld_diff.check_layout(b)
        p = subprocess.run(["readelf", "-lSsW", out], stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=60)
        if p.returncode != 0 or p.stderr:
            problems.append("readelf: " + p.stderr.decode("utf-8", "replace"))
        a = ld_diff.audit(out, out + ".map")
        if a:
            problems.append(a)
        if problems:
            bad += 1
            print("slopld-fuzz-check: %s: FAIL" % path)
            for x in problems[:10]:
                print("    " + x)
    if stats["by_content"] or stats["unverifiable"]:
        bad += 1
        print("slopld-fuzz-check: some relocations were not checked exactly")
    print("slopld-fuzz-check: %d accepted links: %d relocations exact, %d bytes compared, "
          "readelf and the ELF audit on each" % (len(dirs), stats["exact"], stats["bytes"]))
    if bad:
        raise SystemExit("slopld-fuzz-check: FAIL: %d problem(s)" % bad)
    print("slopld-fuzz-check: PASS")


if __name__ == "__main__":
    main()
