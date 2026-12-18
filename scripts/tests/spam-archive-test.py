#!/usr/bin/env python3
"""Stage 8 #11 part 2 (D-129): SPAM's tar reader and patch applier on a real
filesystem, against archives written by Python's tarfile (ustar, GNU and pax
formats, gzip) and diffs written by difflib. Every write happens under
BUILD/test/spam-archive; harmless on the host.

Checks: unpacked trees equal the archive's entries (types, permission bits,
bytes, link targets) with the fixed time on every entry and a private root;
hostile archives (absolute paths, '..', link escapes, hard links out of the tree,
devices, FIFOs, set-ID bits, duplicates, oversized and amplified contents) are
refused with their defined error and create nothing; patches apply exactly, and a
refused patch leaves the tree as it was: every entry's kind, permission bits, bytes
or link target and modification time, with no temporary files left. Access times
are not compared: reading a target to check it may update its access time.
"""
import difflib
import gzip
import io
import os
from pathlib import Path
import random
import resource
import shutil
import signal
import stat
import subprocess
import tarfile
import time

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
probe = build / "bin/spam-archive"
scratch = build / "test/spam-archive"
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
report = reports / f"spam-archive-{stamp}-{os.getpid()}.txt"
TIME = 1_700_000_000
checks = 0
cases = 0
skipped = []


def fresh(name):
    global cases
    cases += 1
    work = scratch / f"{cases:04d}-{name}"
    work.mkdir(parents=True)
    return work


def run(args, data, cwd):
    result = subprocess.run([probe, *args], input=data, capture_output=True, cwd=cwd, timeout=120)
    assert result.returncode in (0, 1), (args, result.returncode, result.stdout, result.stderr)
    return result.returncode, result.stdout.decode().strip()


def check(ok, what):
    global checks
    checks += 1
    assert ok, what


def remove_tree(path):
    # Unlink needs write access to the parent, not the file. Only change
    # opened directories, never a hard-linked file or a symlink target.
    for _, _, _, fd in os.fwalk(path, follow_symlinks=False):
        os.fchmod(fd, 0o700)
    shutil.rmtree(path)


def cleanup_test():
    # Model a previous unpack. Neither link may change the surviving target.
    target = scratch / "target"
    target.mkdir()
    witness = target / "file"
    witness.write_bytes(b"keep")
    locked = scratch / "previous" / "locked"
    locked.mkdir(parents=True)
    os.link(witness, locked / "inside")
    (locked / "link").symlink_to("../../target")
    witness.chmod(0o444)
    target.chmod(0o555)
    locked.chmod(0o500)
    remove_tree(locked.parent)
    check(not locked.parent.exists() and stat.S_IMODE(target.stat().st_mode) == 0o555
          and stat.S_IMODE(witness.stat().st_mode) == 0o444 and witness.read_bytes() == b"keep",
          "cleanup removes a locked tree without changing linked targets")
    remove_tree(target)


# ------------------------------------------------------------------ archives

def make_tar(members, fmt=tarfile.PAX_FORMAT, pax_headers=None, encoding="utf-8"):
    """members: list of (TarInfo, bytes or None)."""
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w", format=fmt, pax_headers=pax_headers or {},
                      encoding=encoding, errors="surrogateescape") as archive:
        for info, data in members:
            archive.addfile(info, io.BytesIO(data) if data is not None else None)
    return buffer.getvalue()


def info(name, kind=tarfile.REGTYPE, mode=0o644, data=None, link=""):
    ti = tarfile.TarInfo(name)
    ti.type = kind
    ti.mode = mode
    ti.mtime = 1234567890
    ti.uid = ti.gid = 1000
    ti.uname = ti.gname = "builder"
    ti.linkname = link
    ti.size = len(data) if data is not None and kind in (tarfile.REGTYPE, tarfile.AREGTYPE) else 0
    return ti, data


def tree(base):
    """{relative path: (kind, permission bits, content or link target, mtime)}.
    The access time is left out on purpose (see the module comment)."""
    out = {}
    for dirpath, dirnames, filenames in os.walk(base):
        for name in dirnames + filenames:
            path = Path(dirpath) / name
            st = path.lstat()
            rel = str(path.relative_to(base))
            if stat.S_ISLNK(st.st_mode):
                out[rel] = ("link", 0o777, os.readlink(path), st.st_mtime_ns)
            elif stat.S_ISDIR(st.st_mode):
                out[rel] = ("dir", stat.S_IMODE(st.st_mode), None, st.st_mtime_ns)
            elif not stat.S_ISREG(st.st_mode):
                # Never open a FIFO or other special file: reading one can block.
                out[rel] = ("special", stat.S_IMODE(st.st_mode), stat.S_IFMT(st.st_mode), st.st_mtime_ns)
            else:
                out[rel] = ("file", stat.S_IMODE(st.st_mode), path.read_bytes(), st.st_mtime_ns)
    return out


def expected_tree(members):
    out = {}
    for ti, data in members:
        name = ti.name.rstrip("/")
        if ti.type == tarfile.DIRTYPE:
            out[name] = ("dir", ti.mode, None, TIME * 10**9)
        elif ti.type == tarfile.SYMTYPE:
            out[name] = ("link", 0o777, ti.linkname, TIME * 10**9)
        elif ti.type == tarfile.LNKTYPE:
            target = out[ti.linkname]
            out[name] = target
        else:
            out[name] = ("file", ti.mode, data, TIME * 10**9)
    return out


def unpack(archive, kind="tar", time_arg=TIME, work=None):
    work = work or fresh("unpack")
    code, output = run(["unpack", kind, "out", str(time_arg)], archive, work)
    return work, code, output


def accept(members, name, **kw):
    for compressed in (False, True):
        archive = make_tar(members, **kw)
        data = gzip.compress(archive, mtime=0) if compressed else archive
        work, code, output = unpack(data, "gz" if compressed else "tar")
        check(code == 0, f"{name}: unpacked ({output})")
        out = work / "out"
        st = out.lstat()
        check(stat.S_IMODE(st.st_mode) == 0o700 and st.st_mtime_ns == TIME * 10**9, f"{name}: private root at TIME")
        got = tree(out)
        want = expected_tree(members)
        check(got == want, f"{name}: tree equals the archive\n got {got}\nwant {want}")


def refuse(archive, error, name, kind="tar"):
    work, code, output = unpack(archive, kind)
    check(code == 1 and output == f"error: {error}", f"{name}: expected {error}, got {code} {output}")
    check(list(work.iterdir()) == [], f"{name}: a refused archive created nothing")


def archive_tests():
    payload = bytes(range(256)) * 9
    long_dir = "src/" + "d" * 120
    members = [
        info("src/", tarfile.DIRTYPE, 0o755),
        info("src/main.c", data=b"int main(void) { return 0; }\n"),
        info("src/configure", mode=0o755, data=b"#!/bin/sh\necho ok\n"),
        info("src/private", mode=0o600, data=payload),
        info("src/readonly", mode=0o444, data=b"ro\n"),
        info("src/empty", data=b""),
        info("src/link", tarfile.SYMTYPE, link="main.c"),
        info("src/dangling", tarfile.SYMTYPE, link="build/out.o"),
        info("src/hard", tarfile.LNKTYPE, link="src/configure"),
        info("src/locked/", tarfile.DIRTYPE, 0o500),
        info("src/locked/inside", data=b"x\n"),
        info(long_dir + "/", tarfile.DIRTYPE, 0o750),
        info(long_dir + "/" + "f" * 120, data=b"deep\n"),
        info("src/up", tarfile.SYMTYPE, link="../src/main.c"),
    ]
    accept(members, "gnu", fmt=tarfile.GNU_FORMAT)
    accept(members, "pax", fmt=tarfile.PAX_FORMAT)
    accept(members, "pax with a global comment", fmt=tarfile.PAX_FORMAT, pax_headers={"comment": "0123abcd"})
    short = [m for m in members if len(m[0].name) < 100]
    accept(short, "ustar", fmt=tarfile.USTAR_FORMAT)
    unicode = [info("été/", tarfile.DIRTYPE, 0o755), info("été/café.txt", data=b"\xc3\xa9\n")]
    accept(unicode, "UTF-8 names (pax)", fmt=tarfile.PAX_FORMAT)
    accept(unicode, "UTF-8 names (GNU)", fmt=tarfile.GNU_FORMAT)
    # Archives larger than one tarfile record, and a deep tree.
    many = [info("t/", tarfile.DIRTYPE, 0o755)] + [info(f"t/f{i:04d}", data=b"%d\n" % i) for i in range(600)]
    accept(many, "600 files")
    deep = []
    path = ""
    for i in range(60):
        path = f"{path}d{i}/"
        deep.append(info(path, tarfile.DIRTYPE, 0o755))
    deep.append(info(path + "leaf", data=b"bottom\n"))
    accept(deep, "60 levels")

    good = make_tar([info("f", data=b"x")])
    hostile = [
        ("absolute path", [info("/etc/passwd", data=b"x")], "Path"),
        ("dot-dot", [info("../escape", data=b"x")], "Path"),
        ("inner dot-dot", [info("a/", tarfile.DIRTYPE), info("a/../../escape", data=b"x")], "Path"),
        ("dot prefix", [info("./x", data=b"x")], "Path"),
        ("absolute symbolic link", [info("l", tarfile.SYMTYPE, link="/etc/passwd")], "Symlink"),
        ("escaping symbolic link", [info("l", tarfile.SYMTYPE, link="../outside")], "Symlink"),
        ("escape through a link chain",
         [info("a", tarfile.SYMTYPE, link="."), info("b", tarfile.SYMTYPE, link="a/../..")], "Symlink"),
        ("write through a symbolic link",
         [info("d/", tarfile.DIRTYPE), info("l", tarfile.SYMTYPE, link="d"), info("l/x", data=b"x")], "Parent"),
        ("hard link out of the tree", [info("h", tarfile.LNKTYPE, link="../etc/passwd")], "HardLink"),
        ("hard link to an absolute path", [info("h", tarfile.LNKTYPE, link="/etc/passwd")], "HardLink"),
        ("hard link to a later entry", [info("h", tarfile.LNKTYPE, link="f"), info("f", data=b"x")], "HardLink"),
        ("character device", [info("dev", tarfile.CHRTYPE)], "EntryType"),
        ("block device", [info("dev", tarfile.BLKTYPE)], "EntryType"),
        ("FIFO", [info("fifo", tarfile.FIFOTYPE)], "EntryType"),
        ("contiguous file", [info("c", tarfile.CONTTYPE, data=b"")], "EntryType"),
        ("set-user-ID", [info("su", mode=0o4755, data=b"x")], "Mode"),
        ("set-group-ID directory", [info("sg/", tarfile.DIRTYPE, 0o2755)], "Mode"),
        ("sticky directory", [info("st/", tarfile.DIRTYPE, 0o1777)], "Mode"),
        ("duplicate file", [info("x", data=b"1"), info("x", data=b"2")], "Duplicate"),
        ("file then directory", [info("x", data=b"1"), info("x/", tarfile.DIRTYPE)], "Duplicate"),
        ("missing parent", [info("a/b", data=b"x")], "Parent"),
    ]
    for name, members_, error in hostile:
        refuse(make_tar(members_, fmt=tarfile.GNU_FORMAT), error, name)
    refuse(make_tar([info("\udcff", data=b"x")], fmt=tarfile.USTAR_FORMAT, encoding="utf-8"), "Path", "non-UTF-8 name")
    refuse(make_tar([info("s", data=b"x")], pax_headers={"GNU.sparse.size": "1"}), "Pax(Key)", "global sparse key")
    x = make_tar([info("x", data=b"1")], fmt=tarfile.PAX_FORMAT, pax_headers={"comment": "c"})
    check(x[156:157] == b"g", "tarfile wrote a global header")

    # Limits. One entry past the entry limit:
    entries = [info(f"f{i}", data=b"") for i in range(4097)]
    refuse(make_tar(entries, fmt=tarfile.GNU_FORMAT), "Limit", "4,097 entries")
    # Amplification: hard links copy their target, and every copy counts.
    big = os.urandom(1 << 20)
    amplified = [info("big", data=big)] + [info(f"h{i}", tarfile.LNKTYPE, link="big") for i in range(256)]
    refuse(make_tar(amplified, fmt=tarfile.GNU_FORMAT), "Limit", "257 MiB through hard links")
    within = [info("big", data=big)] + [info(f"h{i}", tarfile.LNKTYPE, link="big") for i in range(3)]
    work, code, output = unpack(make_tar(within, fmt=tarfile.GNU_FORMAT))
    copies = [(work / "out" / f"h{i}").stat() for i in range(3)]
    check(code == 0 and all(s.st_nlink == 1 and s.st_size == len(big) for s in copies),
          f"hard links become independent copies ({output})")
    claimed = bytearray(good)
    claimed[124:136] = b"77777777777\0"
    tarfile_checksum(claimed)
    refuse(bytes(claimed), "Limit", "entry claiming 8 GiB")

    # Framing and compression.
    refuse(good + b"\x01" + b"\0" * 511, "TrailingData", "trailing data")
    refuse(good[:1024], "Truncated", "no end marker")
    refuse(gzip.compress(good, mtime=0) + b"garbage!!!", "Compression(TrailingData)", "gzip trailing data", "gz")
    refuse(good, "Compression(Header)", "plain tar named .tar.gz", "gz")
    refuse(gzip.compress(good, mtime=0), "Truncated", "gzip named .tar")
    bad_sum = bytearray(good)
    bad_sum[0] ^= 1
    refuse(bytes(bad_sum), "Checksum", "bad checksum")

    # Destinations: an existing name is never merged or followed.
    work = fresh("existing")
    (work / "out").mkdir()
    (work / "out/keep").write_bytes(b"keep")
    _, code, output = unpack(good, work=work)
    check(code == 1 and output == "error: Io(17)" and (work / "out/keep").read_bytes() == b"keep",
          f"existing destination refused ({output})")
    work = fresh("symlink-destination")
    outside = work / "outside"
    outside.mkdir()
    (work / "out").symlink_to(outside)
    _, code, output = unpack(good, work=work)
    check(code == 1 and output == "error: Io(17)" and list(outside.iterdir()) == [],
          f"symbolic link destination refused ({output})")
    work, code, output = unpack(good, time_arg=2**64 - 1)
    check(code == 1 and output == "error: Destination" and list(work.iterdir()) == [], "time beyond a timestamp")
    # The umask does not widen or narrow the recorded modes.
    for mask in (0o000, 0o077):
        previous = os.umask(mask)
        try:
            accept([info("d/", tarfile.DIRTYPE, 0o755), info("d/x", mode=0o644, data=b"x")], f"umask {mask:03o}")
        finally:
            os.umask(previous)


# Validating symbolic links has a bounded cost (review of D-129, P2-1). The worst
# case at every limit: 4,096 entries in a directory 16 levels deep with 240-byte
# names (paths near 4,095 bytes), five chained links whose targets are 4 KiB of
# 'a/../' steps, and 4,075 links to the first of them. Before the fix this took
# hours under emulation (each link re-walked the chain, 8,192 steps with a 4 KiB
# path joined and looked up at each); it must now validate within LINK_BOUND.
LINK_BOUND = 60


def link_archive(to_chain):
    comps = ["d%02d" % i + "x" * 237 for i in range(16)]
    members = [info("/".join(comps[:i]) + "/", tarfile.DIRTYPE, 0o755) for i in range(1, 17)]
    deep = "/".join(comps)
    pad = "a/../" * 817
    for j in range(5):
        members.append(info(f"{deep}/k{j}", tarfile.SYMTYPE, link=pad + (f"k{j + 1}" if j < 4 else "a")))
    for i in range(4096 - len(members)):
        members.append(info(f"{deep}/l{i:05d}", tarfile.SYMTYPE, link="k0" if to_chain else "a"))
    return make_tar(members, fmt=tarfile.GNU_FORMAT)


def link_cost_tests():
    for to_chain, name in ((True, "4,075 links to a 4 KiB chain"), (False, "4,075 links to a short target")):
        archive = link_archive(to_chain)
        work = fresh("link-cost")
        start = time.monotonic()
        try:
            result = subprocess.run([probe, "check"], input=archive, capture_output=True, cwd=work,
                                    timeout=LINK_BOUND)
            output = result.stdout.decode().strip()
        except subprocess.TimeoutExpired:
            output = f"not finished after {LINK_BOUND} s"
        took = time.monotonic() - start
        check(output == "entries: 4096", f"{name}: validated within {LINK_BOUND} s ({output}, {took:.1f} s)")
        print(f"spam-archive: {name}: validated in {took:.1f} s")


def tarfile_checksum(block):
    block[148:156] = b" " * 8
    block[148:156] = b"%06o\0 " % sum(block[:512])


# ------------------------------------------------------------------- patches

def limit_file_size():
    """In the probe's process: writes beyond 64 KiB fail with EFBIG, not SIGXFSZ."""
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (65536, 65536))


def write_tree(base, files):
    for rel, content in files.items():
        path = base / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
        os.utime(path, ns=(10**18, 10**18))


def snapshot(base):
    return tree(base)


def patch(base, text, time_arg=TIME):
    data = text if isinstance(text, bytes) else text.encode()
    return run(["patch", str(time_arg)], data, base)


def unified(old, new, path, context=3):
    """difflib with /dev/null for creations (old None) and deletions (new None)."""
    a = [] if old is None else old.splitlines(keepends=True)
    b = [] if new is None else new.splitlines(keepends=True)
    from_name = "/dev/null" if old is None else f"a/{path}"
    to_name = "/dev/null" if new is None else f"b/{path}"
    return "".join(difflib.unified_diff(a, b, from_name, to_name, n=context))


def refuse_patch(base, text, error, name):
    before = snapshot(base)
    code, output = patch(base, text)
    check(code == 1 and output == f"error: {error}", f"{name}: expected {error}, got {code} {output}")
    check(snapshot(base) == before, f"{name}: the tree is unchanged")


def patch_tests():
    rng = random.Random(0x5a3)
    words = ["alpha\n", "beta\n", "gamma\n", "delta\n", "\n", "  indented\n", "café\n", "x = 1;\n"]
    # Random multi-file patches from difflib: modify, create, delete.
    for n in range(150):
        work = fresh("difflib")
        base = work / "tree"
        files = {}
        olds = {}
        news = {}
        for k in range(rng.randrange(1, 4)):
            path = rng.choice(["f", "src/g.c", "src/sub/h.txt"]) + str(k)
            old = "".join(rng.choice(words) for _ in range(rng.randrange(0, 40)))
            lines = old.splitlines(keepends=True)
            new_lines = []
            for line in lines:
                r = rng.random()
                if r < 0.1:
                    continue
                if r < 0.2:
                    new_lines.append("changed\n")
                    continue
                new_lines.append(line)
                if r < 0.25:
                    new_lines.append("inserted\n")
            new = "".join(new_lines)
            kind = rng.random()
            if kind < 0.15:
                olds[path], news[path] = None, new or "created\n"
            elif kind < 0.3 and old:
                olds[path], news[path] = old, None
            elif old != new:
                olds[path], news[path] = old, new
        for path, old in olds.items():
            if old is not None:
                files[path] = old.encode()
        for path in news:
            Path(base / path).parent.mkdir(parents=True, exist_ok=True)
        base.mkdir(exist_ok=True)
        write_tree(base, files)
        text = "".join(unified(olds[p], news[p], p, rng.randrange(0, 5)) for p in olds)
        if not text:
            continue
        code, output = patch(base, text)
        check(code == 0, f"difflib patch {n} applies ({output})\n{text}")
        for path, new in news.items():
            target = base / path
            if new is None:
                check(not target.exists(), f"difflib patch {n}: {path} deleted")
            else:
                st = target.stat()
                check(target.read_bytes() == new.encode() and st.st_mtime_ns == TIME * 10**9,
                      f"difflib patch {n}: {path} has the new content and TIME")
        leftovers = [p for p in base.rglob(".spam-patch-*")]
        check(leftovers == [], f"difflib patch {n}: no temporary files")

    # Modes are kept; new files are 0644 or git's 100755; parents get TIME.
    work = fresh("modes")
    base = work / "tree"
    write_tree(base, {"bin/run": b"echo a\n", "keep": b"same\n"})
    os.chmod(base / "bin/run", 0o750)
    git = ("diff --git a/bin/run b/bin/run\nindex 0123abc..4567def 100644\n--- a/bin/run\n+++ b/bin/run\n"
           "@@ -1 +1 @@\n-echo a\n+echo b\n"
           "diff --git a/bin/new b/bin/new\nnew file mode 100755\nindex 0000000..89abcde\n--- /dev/null\n+++ b/bin/new\n"
           "@@ -0,0 +1 @@\n+#!/bin/sh\n")
    code, output = patch(base, git)
    check(code == 0, f"git patch applies ({output})")
    check(stat.S_IMODE((base / "bin/run").stat().st_mode) == 0o750, "changed file keeps its mode")
    check(stat.S_IMODE((base / "bin/new").stat().st_mode) == 0o755, "new file mode 100755")
    check((base / "bin").stat().st_mtime_ns == TIME * 10**9, "changed directory gets TIME")
    check((base / "keep").stat().st_mtime_ns == 10**18, "untouched file keeps its time")
    code, output = patch(base, "--- /dev/null\n+++ b/plain\n@@ -0,0 +1 @@\n+x\n")
    check(code == 0 and stat.S_IMODE((base / "plain").stat().st_mode) == 0o644, "plain creation is 0644")
    no_newline = "--- a/plain\n+++ b/plain\n@@ -1 +1 @@\n-x\n+y\n\\ No newline at end of file\n"
    code, output = patch(base, no_newline)
    check(code == 0 and (base / "plain").read_bytes() == b"y", f"no newline at end of file ({output})")

    # Refusals leave everything as it was.
    work = fresh("refusals")
    base = work / "tree"
    write_tree(base, {"f1": b"one\ntwo\nthree\n", "f2": b"a\nb\nc\n", "real/x": b"x\n",
                      "bin.dat": b"a\0b\n", "latin1": b"caf\xe9\n", "linked": b"l\n"})
    (base / "sym").symlink_to("f1")
    (base / "dirlink").symlink_to("real")
    os.link(base / "linked", base / "linked2")
    os.mkfifo(base / "fifo")
    ok_f1 = unified("one\ntwo\nthree\n", "one\nTWO\nthree\n", "f1")
    bad_f2 = unified("a\nB\nc\n", "a\nb2\nc\n", "f2")
    refuse_patch(base, ok_f1 + bad_f2, 'File { path: "f2", problem: Mismatch(1) }', "second file mismatches")
    offset = "--- a/f2\n+++ b/f2\n@@ -2 +2 @@\n-a\n+A\n"
    refuse_patch(base, offset, 'File { path: "f2", problem: Mismatch(1) }', "no offset")
    fuzz = "--- a/f2\n+++ b/f2\n@@ -1,3 +1,3 @@\n a\n-b\n+B\n C\n"
    refuse_patch(base, fuzz, 'File { path: "f2", problem: Mismatch(1) }', "no fuzz")
    refuse_patch(base, unified("one\n", "ONE\n", "sym"), 'File { path: "sym", problem: NotRegular }', "symbolic link target")
    refuse_patch(base, unified("x\n", "y\n", "dirlink/x"), 'File { path: "dirlink/x", problem: NotDirectory }', "through a linked directory")
    refuse_patch(base, unified("l\n", "m\n", "linked"), 'File { path: "linked", problem: Linked }', "hard-linked file")
    refuse_patch(base, unified("", "x\n", "fifo"), 'File { path: "fifo", problem: NotRegular }', "FIFO")
    refuse_patch(base, unified("a\n", "b\n", "bin.dat"), 'File { path: "bin.dat", problem: Binary }', "binary file")
    refuse_patch(base, unified("a\n", "b\n", "latin1"), 'File { path: "latin1", problem: Encoding }', "Latin-1 file")
    refuse_patch(base, unified("a\n", "b\n", "missing"), 'File { path: "missing", problem: Missing }', "missing file")
    refuse_patch(base, unified(None, "x\n", "f1"), 'File { path: "f1", problem: Exists }', "create an existing file")
    refuse_patch(base, unified(None, "x\n", "sym"), 'File { path: "sym", problem: Exists }', "create over a symbolic link")
    refuse_patch(base, unified(None, "x\n", "newdir/x"), 'File { path: "newdir/x", problem: Missing }', "create in a missing directory")
    refuse_patch(base, unified("one\ntwo\n", None, "f1"), 'File { path: "f1", problem: NotEmpty }', "delete part of a file")
    refuse_patch(base, "--- a/../f1\n+++ b/../f1\n@@ -1 +1 @@\n-one\n+x\n",
                 "Patch(Error { kind: Path, line: 2 })", "escape with dot-dot")
    refuse_patch(base, "--- /etc/passwd\n+++ /etc/passwd\n@@ -1 +1 @@\n-root\n+x\n",
                 "Patch(Error { kind: Path, line: 2 })", "absolute path")
    refuse_patch(base, "--- a/f1\n+++ b/f2\n@@ -1 +1 @@\n-one\n+x\n", "Patch(Error { kind: Rename, line: 2 })", "rename")
    refuse_patch(base, "diff --git a/f1 b/f1\nold mode 100644\nnew mode 100755\n",
                 "Patch(Error { kind: Unsupported, line: 2 })", "mode change")
    refuse_patch(base, ok_f1.encode() + b"\0", "Patch(Error { kind: Binary, line: 8 })", "NUL in the patch")
    code, output = patch(base, ok_f1, time_arg=2**64 - 1)
    check(code == 1 and output == "error: Time", "time beyond a timestamp")
    # A write failure after the first file is staged removes what was staged. It
    # needs a directory the probe cannot write: not as root, and not on a shared
    # folder that ignores permission bits (Docker Desktop on macOS).
    before = snapshot(base)
    os.chmod(base / "real", 0o555)
    try:
        os.close(os.open(base / "real/.writable", os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600))
        os.unlink(base / "real/.writable")
        enforced = False
    except PermissionError:
        enforced = True
    os.chmod(base / "real", 0o755)
    if not enforced:
        skipped.append("staging failures (a write and a deletion): directory permissions are not enforced here")
    else:
        os.chmod(base / "real", 0o555)
        try:
            text = ok_f1 + unified("x\n", "y\n", "real/x")
            code, output = patch(base, text)
            check(code == 1 and output == "error: Io(13)", f"unwritable directory fails ({output})")
        finally:
            os.chmod(base / "real", 0o755)
        after = snapshot(base)
        after["real"] = before["real"]
        check(after == before, "a failed staging step leaves no change")
        # A deletion in a directory the probe cannot write fails before anything
        # is replaced (review of D-129, P3-1): the change to f1 is not applied.
        os.chmod(base / "real", 0o555)
        try:
            text = ok_f1 + unified("x\n", None, "real/x")
            code, output = patch(base, text)
            check(code == 1 and output == "error: Io(13)", f"deletion in an unwritable directory fails ({output})")
        finally:
            os.chmod(base / "real", 0o755)
        after = snapshot(base)
        after["real"] = before["real"]
        check(after == before, "a deletion that cannot be staged leaves no change and no temporary file")
    # The same with a file-size limit, which works as any user on any filesystem:
    # the second file's temporary copy fails with EFBIG and the first is removed.
    big = "".join(f"line {i}\n" for i in range(20000))
    before = snapshot(base)
    result = subprocess.run([probe, "patch", str(TIME)], input=(ok_f1 + unified(None, big, "big")).encode(),
                            capture_output=True, cwd=base, timeout=120, preexec_fn=limit_file_size)
    check(result.returncode == 1 and result.stdout.decode().strip() == "error: Io(27)",
          f"file-size limit while staging ({result.stdout!r})")
    check(snapshot(base) == before, "a failed staging step leaves no change and no temporary file")
    code, output = patch(base, ok_f1)
    check(code == 0 and (base / "f1").read_bytes() == b"one\nTWO\nthree\n", "the good patch still applies")


try:
    if not probe.exists():
        raise SystemExit(f"spam-archive: FAIL: {probe} is missing; run 'make spam-archive-run'")
    if scratch.exists():
        remove_tree(scratch)
    scratch.mkdir(parents=True)
    cleanup_test()
    archive_tests()
    link_cost_tests()
    patch_tests()
    skips = "".join(f"skipped: {s}\n" for s in skipped)
    report.write_text(f"test: spam-archive (Stage 8 #11 part 2, D-129)\nresult: PASS\nchecks: {checks}\ncases: {cases}\n{skips}")
    for s in skipped:
        print(f"spam-archive: SKIP: {s}")
    print(f"spam-archive: PASS ({checks} checks, {cases} cases, {len(skipped)} skipped); report: {report}")
except Exception as error:
    report.write_text(f"test: spam-archive (Stage 8 #11 part 2, D-129)\nresult: FAIL\nchecks: {checks}\nerror: {error}\n")
    print(f"spam-archive: FAIL: {error}")
    raise
