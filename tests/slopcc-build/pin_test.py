#!/usr/bin/env python3
"""The pinned release of slopcc (make slopcc-pin-test, D-278): what make fetches, unpacks and
refuses.

The curl in the PATH is a stand-in without a network. It gives the files in WORK/served and
writes down each call. make runs with a lock, a download directory and a BUILD of its own:
  - the real release must be unpacked with the files and modes that it has, and used by the build;
  - a second run must neither fetch nor write anything, also when only the download or only the
    unpacked files are left;
  - another lock must fetch the other release and give the build its tools;
  - a wrong SHA-256, a truncated or failed download, a damaged file from an earlier download, a
    lock that is not one https line and any change of what was unpacked must be noticed. After the
    cause is gone the next make must work;
  - so must a release whose lists do not name exactly its files, one with a link, a device or two
    entries of one name, and a host without curl;
  - a directory that the program did not make must stay, also one that has a slopcc.lock as
    slopcc-build/ has. A run that is stopped at any of its changes must not stop the next one.
Last, slopcc-build/slopcc.lock must have the form that released_inputs.py accepts.

Environment: BUILD, MAKE.
"""
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import released_inputs  # noqa: E402

BUILD = Path(os.environ["BUILD"]).resolve()
LOCK = ROOT / "slopcc-build/slopcc.lock"
WORK = BUILD / "test/slopcc-pin"
SERVED, DOWNLOADS, OWN = WORK / "served", WORK / "downloads", WORK / "build"
CALLS, PIN = WORK / "calls", WORK / "slopcc.lock"
SITE = "https://release.invalid"  # a name that no network has
TOOLS = ("slopcc", "slopas", "sloparc", "slopld")
CURL = f"""#!/bin/sh
echo "$*" >>"{CALLS}"
[ "$#" = 11 ] && [ "$1 $2 $3 $4 $5 $6 $7 $8 $9" = \\
    "--fail --silent --show-error --location --retry 3 --proto =https --output" ] || exit 2
name="{SERVED}/${{11##*/}}"
[ -e "$name" ] || {{ echo half >"${{10}}"; echo "curl: broken" >&2; exit 18; }}
exec cp "$name" "${{10}}"
"""
# Runs slopcc-pin.py, but ends it at its change number N below a directory.
STOP = """
import os, runpy, sys
top, left = sys.argv.pop(1), int(sys.argv.pop(1))
CHANGES = {"os.mkdir", "os.remove", "os.rename", "os.rmdir", "os.chmod"}
def hook(event, args):
    global left
    if event == "open" and isinstance(args[2], int) and args[2] & (os.O_WRONLY | os.O_RDWR) \\
            and str(args[0]).startswith(top) or event in CHANGES:
        left -= 1
        if left < 0:
            os._exit(9)
sys.addaudithook(hook)
sys.path.insert(0, os.path.dirname(sys.argv[1]))
del sys.argv[0]
runpy.run_path(sys.argv[0], run_name="__main__")
"""
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"slopcc-pin-test: FAIL: {what}")


def sha(content):
    return hashlib.sha256(content).hexdigest()


def archive(files, *more):
    """A release.tar of {name: (mode, bytes)}, as slopcc's CI makes it, and the entries `more`."""
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w") as tar:
        for name, (mode, content) in sorted(files.items()):
            info = tarfile.TarInfo(f"release/{name}")
            info.mode, info.size = mode, len(content)
            tar.addfile(info, io.BytesIO(content))
        for info in more:
            tar.addfile(info, io.BytesIO(b"\0" * info.size))
    return data.getvalue()


def entry(kind, name, **fields):
    """An entry of another kind for an archive."""
    info = tarfile.TarInfo(f"release/{name}")
    info.type = kind
    for field, value in fields.items():
        setattr(info, field, value)
    return info


def with_sums(files):
    """The files with the lists that make release writes."""
    files = {name: entry for name, entry in files.items() if not name.endswith("SHA256SUMS")}
    for package in sorted({name.split("/")[0] for name in files}):
        inside = {name.removeprefix(f"{package}/"): content
                  for name, (_, content) in files.items() if name.startswith(f"{package}/")}
        files[f"{package}/SHA256SUMS"] = (0o644, "".join(
            f"{sha(content)}  {name}\n" for name, content in sorted(inside.items())).encode())
    files["SHA256SUMS"] = (0o644, "".join(
        f"{sha(content)}  {name}\n" for name, (_, content) in sorted(files.items())
        if name.endswith("/SHA256SUMS")).encode())
    return files


def pin(name, content, digest=None):
    """Put a release where curl finds it, and the lock that names it."""
    (SERVED / name).write_bytes(content)
    PIN.write_text(f"{digest or sha(content)} {SITE}/{name}\n")


def run(target=None, path=None):
    """(status, output, how often curl ran) of a make of the target, or without one of the program
    that make runs, which is quicker. `path` replaces the PATH."""
    CALLS.write_text("")
    env = {name: value for name, value in os.environ.items()
           if name not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")
           and not name.startswith("SLOPB")}
    command = [os.environ["MAKE"], "--no-print-directory", f"BUILD={OWN}", f"SLOPCC_LOCK={PIN}",
               target] if target else [
                   sys.executable, "-B", "scripts/slopcc-pin.py", PIN, DOWNLOADS, OUT]
    result = subprocess.run(
        command, cwd=ROOT, text=True, errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        env={**env, "PATH": str(path or f"{WORK}/bin:{os.environ['PATH']}"),
             "SLOPCC_DOWNLOADS": str(DOWNLOADS)})
    return result.returncode, result.stdout, len(CALLS.read_text().splitlines())


def unpacked():
    """{name: (mode, bytes)} of what make unpacked, without its own two files."""
    return {path.relative_to(OUT).as_posix(): (path.stat().st_mode & 0o7777, path.read_bytes())
            for path in OUT.rglob("*") if path.is_file()
            and path not in (STAMP, OUT / "slopcc.lock")}


def there(files):
    """Where the files of a release have to be."""
    places = {}
    for name, entry in files.items():
        package, part, path = (name.split("/", 2) + ["", ""])[:3]
        if path:
            places[f"{ {'tree': 'packages', 'recipe': 'recipes'}[part] }/{package}/{path}"] = entry
    return places


def refused(message, what, fetches, target=None):
    status, output, calls = run(target)
    check(status != 0 and message in output, f"{what}: expected '{message}': {output}")
    check(calls == fetches, f"{what}: curl ran {calls} times, not {fetches}")
    check(not list(DOWNLOADS.glob("*.part")), f"{what}: a part of a download is left")


def good(files, what, fetches, target=None):
    status, output, calls = run(target)
    check(status == 0 and unpacked() == there(files), f"{what}: {output}")
    check(calls == fetches, f"{what}: curl ran {calls} times, not {fetches}")


def stopped():
    """Every place where an update can be stopped; the next run must go on."""
    small = [with_sums({"slopcc/tree/package.toml": (0o644, text),
                        "slopcc/tree/payload/bin/slopcc": (0o755, text),
                        "slopcc/recipe/build.sh": (0o644, text)}) for text in (b"one", b"two")]
    pin("small-0.tar", archive(small[0]))
    old = PIN.read_text()
    good(small[0], "a small release", 1)
    pin("small-1.tar", archive(small[1]))
    new = PIN.read_text()
    good(small[1], "another small release", 1)
    points = 0
    while True:
        PIN.write_text(old)
        good(small[0], f"the old release before stop {points}", 0)
        PIN.write_text(new)
        status = subprocess.run([sys.executable, "-B", "-c", STOP, OUT.parent, str(points),
                                 "scripts/slopcc-pin.py", PIN, DOWNLOADS, OUT], cwd=ROOT,
                                capture_output=True, check=False).returncode
        good(small[1], f"after a run that was stopped at its change {points}", 0)
        if status == 0:
            break
        check(status == 9, f"stop {points}: status {status}")
        points += 1
    check(points > 15, f"an update has only {points} changes to stop at")


def main():
    global OUT, STAMP
    shutil.rmtree(WORK, ignore_errors=True)
    for path in (SERVED, WORK / "bin"):
        path.mkdir(parents=True)
    (WORK / "bin/curl").write_text(CURL)
    (WORK / "bin/curl").chmod(0o755)

    digest, _ = LOCK.read_text().split()
    check(released_inputs.PIN.fullmatch(LOCK.read_bytes()), f"{LOCK} has another form")
    real = (Path(os.environ["SLOPCC_DOWNLOADS"]) / f"slopcc-{digest}.tar").read_bytes()
    with tarfile.open(fileobj=io.BytesIO(real)) as tar:
        files = {member.name.removeprefix("release/"): (member.mode, tar.extractfile(member).read())
                 for member in tar if member.isfile()}
    check(with_sums(files).keys() == files.keys(), "this test does not know the release's lists")
    OUT = OWN / os.environ["PINNED"]
    STAMP = OUT / "SHA256SUMS"

    pin("one.tar", real)
    good(files, "the real release", 1, STAMP)
    before = {path: path.stat().st_mtime_ns for path in OUT.rglob("*")}
    good(files, "the second make", 0, STAMP)
    check(before == {path: path.stat().st_mtime_ns for path in OUT.rglob("*")},
          "the second make wrote something")
    status, output, _ = run(OWN / "slop.tools")
    record = (OWN / "slop.tools").read_text()
    check(status == 0 and [line.split() for line in record.splitlines()] == [
        [sha(files[f"slopcc/tree/payload/bin/{tool}"][1]), tool] for tool in TOOLS],
          f"the slopcc build does not use the pinned tools: {output}{record}")
    shutil.rmtree(DOWNLOADS)
    good(files, "only the unpacked files are left", 0)
    shutil.rmtree(OUT)
    good(files, "both are gone", 1)
    shutil.rmtree(OUT)
    good(files, "only the download is left", 0)

    # What was unpacked is changed: refused, without repair, until it is deleted.
    tool = OUT / "packages/slopcc/payload/bin/slopas"
    recipe = OUT / "recipes/slopcc/build.sh"

    def edit(path):
        path.write_bytes(path.read_bytes() + b"\n")

    for what, change, name in (
            ("a changed tool", lambda: edit(tool), tool),
            ("a changed recipe", lambda: edit(recipe), recipe),
            ("a missing tool", tool.unlink, tool),
            ("a tool that nobody can run", lambda: tool.chmod(0o644), tool),
            ("a new file", (OUT / "recipes/new").touch, OUT / "recipes/new"),
            ("a changed list", lambda: edit(STAMP), OUT),
            ("no list", STAMP.unlink, STAMP)):
        change()
        refused(f"{name}", what, 0)
        refused("pins: delete", f"{what}, again", 0, OWN / "slop.tools")
        shutil.rmtree(OUT)
        good(files, f"{what}, deleted", 0)

    # What the program did not make is not removed, neither in the place of OUT nor of its part.
    part, own = OUT.with_name(f"{OUT.name}.new"), OWN / "own"
    own.mkdir()
    (own / "slopcc.lock").write_text("")
    for path in (OUT, part):
        for what, make in (("a directory", path.mkdir), ("a link", lambda: path.symlink_to(own))):
            shutil.rmtree(OUT, ignore_errors=True)
            make()
            (path / "mine").write_text("kept\n")
            refused(f"{path} is there, but was not made by", f"{what} at {path.name}", 0)
            check((path / "mine").read_text() == "kept\n", f"{what} at {path.name} was changed")
            path.unlink() if path.is_symlink() else shutil.rmtree(path)
    part.mkdir()  # what a stopped run leaves
    (part / "slopcc.lock").write_text(PIN.read_text())
    good(files, "after a stopped run", 0)
    check(not part.exists(), "the part of a stopped run is left")
    # A foreign directory can have a file with the name of the lock, or one of the other names.
    for names in (("slopcc.lock", "rules.mk"), ("packages/theirs",)):
        shutil.rmtree(OUT)
        for name in names:
            (OUT / name).parent.mkdir(parents=True, exist_ok=True)
            (OUT / name).write_text("theirs\n")
        refused(f"{OUT} is there, but was not made by", f"a directory with {names}", 0)
        check(all((OUT / name).read_text() == "theirs\n" for name in names),
              f"a directory with {names} was changed")
    shutil.rmtree(OUT)
    stopped()
    pin("one.tar", real)

    # Another release: slopas has one more byte, which changes only its hash.
    mode, content = files["slopcc/tree/payload/bin/slopas"]
    other = with_sums({**files, "slopcc/tree/payload/bin/slopas": (mode, content + b"\0")})
    pin("two.tar", archive(other))
    good(other, "another lock", 1, STAMP)
    status, output, _ = run(OWN / "slop.tools")
    check(status == 0 and sha(content + b"\0") in (OWN / "slop.tools").read_text(),
          f"another lock does not give the slopcc build its tools: {output}")
    pin("one.tar", real)
    good(files, "the first lock again", 0)

    # Downloads that are not what the lock names. The unpacked release stays as it is.
    changed = archive(with_sums({**files, "slopcc/tree/package.toml": (0o644, b"changed\n")}))
    pin("three.tar", changed, sha(b"another"))
    refused(f"has the SHA-256 {sha(changed)}, not {sha(b'another')}", "a wrong SHA-256", 1)
    pin("three.tar", changed[:len(changed) // 2], sha(changed))
    refused("has the SHA-256", "a truncated download", 1)
    (SERVED / "three.tar").unlink()
    refused("curl failed with status 18", "a failed download", 1)
    check(unpacked() == there(files), "a refused download changed what was unpacked")
    pin("one.tar", real)
    good(files, "after the refused downloads", 0)
    kept = DOWNLOADS / f"slopcc-{sha(real)}.tar"
    kept.write_bytes(real[:-1])
    shutil.rmtree(OUT)
    good(files, "a damaged file from an earlier download", 1)
    check(kept.read_bytes() == real, "the damaged file was kept")

    line = PIN.read_text().rstrip("\n")
    for text in (f"{line} extra\n", f"{line}\n{line}\n", f"{line}\n\n", f" {line}\n", "",
                 f"{line[:64].upper()}{line[64:]}\n", line.replace("https", "http") + "\n"):
        PIN.write_text(text)
        refused("is not one line with a SHA-256 and an https address", f"the lock {text!r}", 0)

    # Releases with the right SHA-256 whose contents are not those of a release.
    small = with_sums({"slopcc/tree/package.toml": (0o644, b"x\n"),
                       "slopcc/tree/payload/bin/slopcc": (0o755, b"y\n")})
    for number, (what, broken, message) in enumerate((
            ("a file with other bytes than listed",
             {**small, "slopcc/tree/package.toml": (0o644, b"z\n")}, "slopcc/tree/package.toml in"),
            ("a file that is not listed",
             {**small, "slopcc/tree/more": (0o644, b"z\n")}, "slopcc/tree/more in"),
            ("a listed file that is missing",
             {name: entry for name, entry in small.items() if not name.endswith(".toml")},
             "slopcc/tree/package.toml in"),
            ("no list of all", {name: entry for name, entry in small.items()
                                if name != "SHA256SUMS"}, "the release has no SHA256SUMS"),
            ("a file beside the tree and the recipe",
             with_sums({**small, "slopcc/TEST-ONLY": (0o644, b"")}), "slopcc/TEST-ONLY, which"),
            ("no slopcc", with_sums({"other/tree/package.toml": (0o644, b"x\n")}),
             "no package slopcc"),
            ("a name out of the directory",
             with_sums({**small, "slopcc/tree/../../../x": (0o644, b"")}), "not a plain"))):
        pin(f"small-{number}.tar", archive(broken))
        refused(message, what, 1)
        check(not (WORK / "x").exists() and not (OWN / "x").exists(), f"{what}: it was written")
    program = "slopcc/tree/payload/bin/slopcc"
    for number, (what, extra) in enumerate((
            ("a symbolic link", entry(tarfile.SYMTYPE, "slopcc/tree/link", linkname="/etc/passwd")),
            ("a hard link", entry(tarfile.LNKTYPE, "slopcc/tree/link", linkname=f"release/{program}")),
            ("a device", entry(tarfile.CHRTYPE, "slopcc/tree/null", devmajor=1, devminor=3)),
            ("a pipe", entry(tarfile.FIFOTYPE, "slopcc/tree/pipe")),
            ("a second entry of one name", entry(tarfile.REGTYPE, program, size=2)))):
        pin(f"kind-{number}.tar", archive(small, extra))
        refused(f"the release has the entry {extra.name}", what, 1)
        check(not (OUT / "packages/slopcc/link").is_symlink(), f"{what}: it was written")
    pin("no-curl.tar", archive(small))
    (WORK / "bin/curl").rename(WORK / "bin/not-curl")
    status, output, _ = run(path=WORK / "bin")
    check(status != 0 and "cannot run curl" in output and "Traceback" not in output
          and not list(DOWNLOADS.glob("*.part")), f"a host without curl: {output}")
    (WORK / "bin/not-curl").rename(WORK / "bin/curl")
    pin("small.tar", archive(small))
    good(small, "a small release", 1)
    print(f"slopcc-pin-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
