#!/usr/bin/env python3
"""The pinned kernel (make kernel-pin-test, D-283): what kernel-pin.py unpacks, keeps and refuses.

The curl in the PATH is a stand-in without a network. It gives the files in WORK/served. The archives
are small ones with the names of the real one, and a text in place of the kernel. Which rules fetch the
kernel is checked by run-test-images-test, and how curl is called by slopcc-pin-test.

Then make chooses the drivers of the network images with the kernel of a lock. After a change it must
take the other kernel, whatever the times of the files say, and after none it must build nothing.

Last, scripts/kernel.lock must name a release of Slopinux/kernel.

Environment: BUILD, MAKE.
"""
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile

import kernelfixture

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(os.environ["BUILD"]).resolve() / "test/kernel-pin"
SERVED, DOWNLOADS, OUT, LOCK = (WORK / name for name in ("served", "downloads", "kernel", "lock"))
SITE = "https://release.invalid"  # a name that no network has
MODULES = "lib/modules/7.4.0-test"
FILES = {f"{MODULES}/vmlinuz": b"the kernel\n", f"{MODULES}/modules.builtin": b"kernel/a.ko\n",
         "config": b"CONFIG_A=y\n", "COPYING": b"GPL\n"}
CURL = f"""#!/bin/sh
for url; do :; done
while [ "$1" != --output ]; do shift; done
name="{SERVED}/${{url##*/}}"
[ -e "$name" ] || {{ echo "curl: no such file" >&2; exit 22; }}
echo fetched >>"{WORK}/calls"
exec cp "$name" "$2"
"""
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"kernel-pin-test: FAIL: {what}")


def archive(files, *more, sums=None, top="kernel-7.4-1"):
    """An archive of {name: bytes} with its SHA256SUMS, or with `sums`, and the entries `more`."""
    if sums is None:
        sums = "".join(f"{hashlib.sha256(content).hexdigest()}  {name}\n"
                       for name, content in sorted(files.items()))
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w") as tar:
        for name, content in sorted({**files, "SHA256SUMS": sums.encode()}.items()):
            info = tarfile.TarInfo(f"{top}/{name}")
            info.size = len(content)
            tar.addfile(info, io.BytesIO(content))
        for info in more:
            tar.addfile(info, io.BytesIO(b"\0" * info.size))
    return gzip.compress(data.getvalue())


def entry(name, kind=tarfile.REGTYPE, target=""):
    info = tarfile.TarInfo(name)
    info.type, info.linkname = kind, target
    return info


def serve(content, name="kernel.tar.gz", digest=None):
    """Put the archive on the site and its pin into the lock."""
    (SERVED / name).write_bytes(content)
    LOCK.write_text(f"{digest or hashlib.sha256(content).hexdigest()} {SITE}/{name}\n")


def start():
    return subprocess.Popen([sys.executable, "-B", ROOT / "scripts/kernel-pin.py", LOCK, DOWNLOADS, OUT],
                            env=dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}"),
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


def run(process=None):
    process = process or start()
    try:
        output, _ = process.communicate(timeout=60)
    except subprocess.TimeoutExpired:
        process.kill()
        return None, "it hangs"
    return process.returncode, output


def tree():
    return {str(path.relative_to(OUT)): path.read_bytes() for path in OUT.rglob("*") if path.is_file()}


def calls():
    path = WORK / "calls"
    return len(path.read_text().splitlines()) if path.exists() else 0


def refused(what, reason):
    """The run stops for this reason, and what was there before stays."""
    before = tree()
    status, output = run()
    last = output.splitlines()[-1]
    check(status == 1 and last.startswith("kernel-pin") and reason in last,
          f"{what}: status {status}: {output.strip()}")
    check(tree() == before and not list(DOWNLOADS.glob("*.part")), f"{what} changed files")


def made(what, *settings):
    """make builds the list of the network images' drivers, in a build directory of its own."""
    build = WORK / "make"
    env = {name: value for name, value in os.environ.items()
           if name not in ("KERNEL", "MODULES_ROOT", "MAKEFLAGS", "MAKEOVERRIDES", "MFLAGS")}
    env["PATH"] = f"{WORK / 'bin'}:{env['PATH']}"
    result = subprocess.run([os.environ["MAKE"], "--no-print-directory", f"BUILD={build}",
                             f"KERNEL_LOCK={LOCK}", f"SLOPCC_DOWNLOADS={DOWNLOADS}", *settings,
                             build / "kmods-net/load-order"],
                            cwd=ROOT, env=env, capture_output=True, text=True, check=False)
    check(result.returncode == 0, f"make, {what}: {result.stdout}{result.stderr}")
    times = [path.stat().st_mtime_ns if path.exists() else 0
             for path in (build / "kernel/vmlinuz", build / "kmods-net/load-order")]
    return json.loads((build / "kmods-net/selected-kernel").read_text()), times


def test_make():
    """What make does with a kernel that is there already."""
    shutil.rmtree(DOWNLOADS)
    out, locks = WORK / "make/kernel", {}
    for name in ("7.4.0-one", "7.4.0-two"):
        kernelfixture.kernel(WORK / name, name)
        serve(archive({f"lib/modules/{name}/vmlinuz": (WORK / name).read_bytes(),
                       f"lib/modules/{name}/modules.builtin": b"a/virtio_pci.ko\na/virtio_net.ko\n",
                       "config": name.encode()}), f"{name}.tar.gz")
        locks[name] = LOCK.read_bytes()

    def lock(name):
        LOCK.write_bytes(locks[name])
        os.utime(LOCK, (1, 1))

    def kernel_of(what, name, *settings):
        selected, times = made(what, *settings)
        check(selected["release"] == name and
              (out / "vmlinuz").read_bytes() == (WORK / name).read_bytes() and
              sorted(path.name for path in (out / "lib/modules").iterdir()) == [name],
              f"make, {what}: the kernel is {selected['release']}, not {name}")
        return times

    lock("7.4.0-one")
    first = kernel_of("the first time", "7.4.0-one")
    fetched = calls()
    check(kernel_of("without a change", "7.4.0-one") == first, "make built something without a change")
    os.utime(LOCK)
    check(kernel_of("with a new time only", "7.4.0-one") == first, "make built something for a time")

    LOCK.write_bytes(locks["7.4.0-one"].rstrip())
    check(kernel_of("a lock without a line end", "7.4.0-one") == first and
          kernel_of("a lock without a line end, again", "7.4.0-one") == first,
          "make built something for a line end")
    shutil.rmtree(out)
    kernel_of("a lock without a line end and no kernel", "7.4.0-one")
    first = kernel_of("the same again", "7.4.0-one")

    lock("7.4.0-two")
    second = kernel_of("another lock with an old time", "7.4.0-two")
    check(second[0] > first[0] and second[1] > first[1], "the drivers were not chosen again")
    lock("7.4.0-one")
    kernel_of("back to the first lock", "7.4.0-one")
    check(calls() == fetched + 1, f"{calls() - fetched} downloads instead of 1")

    # A tree that is not whole, also with old times.
    builtin = out / "lib/modules/7.4.0-one/modules.builtin"
    for what, change in (("a changed file", lambda: builtin.write_bytes(b"x")),
                         ("a missing file", builtin.unlink),
                         ("another file", (out / "lib/new").touch),
                         ("a changed kernel", lambda: (out / "vmlinuz").write_bytes(b"x")),
                         ("a `pinned` of the lock alone",
                          lambda: (out / "pinned").write_bytes(locks["7.4.0-one"]))):
        change()
        for path in (*out.rglob("*"), out):
            os.utime(path, (1, 1))
        kernel_of(what, "7.4.0-one")
        check(builtin.stat().st_size > 1 and not (out / "lib/new").exists(), f"{what} stayed")
    check(calls() == fetched + 1, "the kept archives were not used")

    # KERNEL=FILE neither needs the pinned kernel nor changes it.
    before = {path: path.stat().st_mtime_ns for path in out.rglob("*")}
    LOCK.unlink()
    other = kernelfixture.write(WORK / "other")
    selected, _ = made("KERNEL=FILE", *(f"{name}={value}" for name, value in other.items()))
    check(selected["release"] == "host-test" and
          before == {path: path.stat().st_mtime_ns for path in out.rglob("*")},
          f"KERNEL=FILE used {selected['release']} or changed the pinned kernel")


def main():
    if WORK.exists():
        shutil.rmtree(WORK)
    for path in (SERVED, WORK / "bin"):
        path.mkdir(parents=True)
    (WORK / "bin/curl").write_text(CURL)
    (WORK / "bin/curl").chmod(0o755)

    good = archive(FILES)
    serve(good)
    status, output = run()
    found = tree()
    check(status == 0 and "kernel-pin: 5 files" in output, f"the archive was refused: {output}")
    check(found.pop("vmlinuz", None) == FILES[f"{MODULES}/vmlinuz"], "vmlinuz is not the kernel")
    pinned = found.pop("pinned", b"").decode().splitlines(keepends=True)
    sums = [f"{hashlib.sha256(tree()[name]).hexdigest()}  {name}\n" for name in ("vmlinuz", *found)]
    check(pinned[:1] == [LOCK.read_text()] and sorted(pinned[1:]) == sorted(sums),
          f"pinned is {pinned}")
    check(found.pop("SHA256SUMS", None) is not None and found == FILES, f"OUT has {sorted(found)}")
    check({path.stat().st_mode & 0o777 for path in OUT.rglob("*") if path.is_file()} == {0o644},
          "a file has another mode than 0644")

    # Unpacked again without a network, also over an unfinished run; a file of another run goes.
    (SERVED / "kernel.tar.gz").unlink()
    (OUT / "old").touch()
    shutil.copytree(OUT, WORK / "kernel.new")
    status, output = run()
    check(status == 0 and calls() == 1 and not (OUT / "old").exists() and
          not (WORK / "kernel.new").exists(), f"the kept archive was not used: {output}")

    other = {**FILES, f"{MODULES}/vmlinuz": b"another kernel\n"}
    serve(archive(other), "other.tar.gz")
    status, output = run()
    check(status == 0 and calls() == 2 and (OUT / "vmlinuz").read_bytes() == b"another kernel\n",
          f"another lock did not give the other kernel: {output}")

    # Several runs at the same time: one unpacks, and all end well with a whole tree.
    whole = tree()
    for attempt in range(8):
        (OUT / "config").write_text(str(attempt))
        ended = [run(process) for process in [start() for _ in range(4)]]
        check([status for status, _ in ended] == [0] * 4 and tree() == whole and
              sum("files of" in output for _, output in ended) == 1, f"four runs at a time: {ended}")

    # Links and pipes in OUT are neither read nor followed. They go, and the target of a link stays.
    beside = WORK / "beside"
    (beside / "directory").mkdir(parents=True)
    (beside / "directory/file").write_text("theirs")

    def linked(name):
        (OUT / name).rename(beside / Path(name).name)
        (OUT / name).symlink_to(beside / Path(name).name)

    for what, change in (("a pipe", lambda: os.mkfifo(OUT / "lib/pipe")),
                         ("a link to a directory", lambda: (OUT / "more").symlink_to(beside / "directory")),
                         ("a link to nothing", lambda: (OUT / "more").symlink_to("nothing")),
                         ("a link to the same kernel", lambda: linked("vmlinuz")),
                         ("a link to the same list", lambda: linked(f"{MODULES}/modules.builtin"))):
        change()
        kept = {path: path.read_bytes() for path in beside.rglob("*") if path.is_file()}
        status, output = run()
        check(status == 0 and tree() == whole, f"{what} in OUT: {status}: {output}")
        check(not [path for path in OUT.rglob("*") if path.is_symlink() or path.is_fifo()], f"{what} stayed")
        check(kept == {path: path.read_bytes() for path in beside.rglob("*") if path.is_file()},
              f"{what}: its target changed")

    # Stopped while the old tree is deleted: `pinned` goes last, so the next run knows its own.
    shutil.rmtree(OUT / "lib")
    status, output = run()
    check(status == 0 and tree() == whole, f"after a stopped run: {output}")

    broken = "is not what its SHA256SUMS says"
    link = entry("kernel-7.4-1/link", tarfile.SYMTYPE, "/etc/passwd")
    lines = [f"{hashlib.sha256(content).hexdigest()}  {name}\n" for name, content in FILES.items()]
    without = {name: content for name, content in FILES.items() if not name.endswith("vmlinuz")}
    for what, content, reason in (
            ("a changed file", archive({**FILES, "config": b"x"}, sums="".join(lines)), f"config in the archive {broken}"),
            ("a file that no list names", archive(FILES, sums="".join(lines[1:])), broken),
            ("a missing file", archive(without, sums="".join(lines)), broken),
            ("a symbolic link", archive(FILES, link), "the entry kernel-7.4-1/link"),
            ("a device", archive(FILES, entry("kernel-7.4-1/null", tarfile.CHRTYPE)), "the entry kernel-7.4-1/null"),
            ("a file twice", archive(FILES, entry("kernel-7.4-1/config")), "the entry kernel-7.4-1/config"),
            ("a path that leaves OUT", archive(FILES, entry("kernel-7.4-1/../x")), "not a plain relative path"),
            ("two top directories", archive(FILES, entry("other", tarfile.DIRTYPE)), "2 top directories"),
            ("a file at the top", archive(FILES, entry("file")), "the entry file"),
            ("no kernel", archive(without), "0 kernels"),
            ("two kernels", archive({**FILES, "lib/modules/7.5/vmlinuz": b"x"}), "2 kernels"),
            ("a file with the name of one of its own", archive({**FILES, "pinned": b"x"}), "the entry pinned"),
            ("no archive", b"not an archive", "cannot be read"),
            ("a cut archive", good[:-20], "cannot be read")):
        serve(content, "bad.tar.gz")
        refused(what, reason)

    serve(good, "wrong.tar.gz", "0" * 64)
    refused("a wrong SHA-256", f"not {'0' * 64}")
    LOCK.write_text(f"{'1' * 64} {SITE}/none.tar.gz\n")
    refused("a failed download", "curl failed with status 22")
    for text in ("", "x\n", f"{'1' * 64} http://release.invalid/k\n", LOCK.read_text() * 2):
        LOCK.write_text(text)
        refused(f"the lock {text!r}", "is not one line")
    LOCK.unlink()
    refused("a missing lock", "No such file")

    # What this program did not make stays.
    serve(good)
    for what, change in (("without `pinned`", lambda: None),
                         ("with a pipe", lambda: os.mkfifo(OUT / "pinned")),
                         ("with another `pinned`", lambda: (OUT / "pinned").write_text("theirs\n")),
                         ("with a link", lambda: (OUT / "pinned").symlink_to(LOCK))):
        (OUT / "pinned").unlink(missing_ok=True)
        change()
        refused(f"an OUT of somebody else, {what}", "was not made by this program")
    shutil.rmtree(OUT)
    (WORK / "elsewhere").mkdir()
    (WORK / "elsewhere/pinned").touch()
    OUT.symlink_to("elsewhere")
    refused("a link in the place of OUT", "was not made by this program")
    check(OUT.is_symlink() and (WORK / "elsewhere/pinned").exists(), "the link was followed")

    test_make()

    lock = (ROOT / "scripts/kernel.lock").read_text()
    check(re.fullmatch(r"[0-9a-f]{64} https://github\.com/Slopinux/kernel/releases/download/v([0-9.]+-[0-9]+)/"
                       r"slopinux-kernel-\1\.tar\.gz\n", lock), f"scripts/kernel.lock is {lock!r}")
    print(f"kernel-pin-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
