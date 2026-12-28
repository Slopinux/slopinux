#!/usr/bin/env python3
"""Build the reproducible QEMU-only image of the spam build suite (D-133).

/init is spam-build-selftest; /bin holds the real spam, slopsh and slopbox (with
the command links the recipes' scripts use) and the sandbox-probe helper, and is
the base /bin the build sandbox shows read-only. /fixtures holds four recipes
that share one source archive: `hello` (a patch, an option and probes of what the
script must not reach), `suid` (leaves a set-user-ID file in $DESTDIR), `slow`
(sleeps past a short time limit) and `deps` (D-139: declares the build dependency
`greeter`, which needs `greetlib` at run time; the self-test packages and publishes
both into a repository of the user's, then the script reads and runs them at
/deps/greeter and /deps/greetlib and probes what it must not do). The self-test copies them after it moves the
root onto a tmpfs.

With the argument `slopcc-package` it builds the image of run-test-slopcc-package instead
(D-219): the same programs without sandbox-probe, and in /fixtures the packages and the recipe of
the pinned slopcc release (the self-test runs its second suite when it finds them) and those of
slophello, which `make slopcc-packages slophello-package` write, the package that
sloplibc's own repository prepares, and in /fixtures/reference the slophello that a recipe must
give with that library (D-261).
"""
from pathlib import Path
import gzip
import io
import os
import shutil
import subprocess
import sys
import tarfile
import hashlib

root = Path(__file__).resolve().parents[1]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
if not build.is_relative_to(root / "build"):
    raise SystemExit("BUILD must be inside the repository's build directory")
if sys.argv[1:] not in ([], ["slopcc-package"]):
    raise SystemExit(f"usage: make-spam-build-initramfs.py [slopcc-package], not {sys.argv[1:]}")
slopcc = len(sys.argv) == 2
image = "slopcc-package" if slopcc else "spam-build"
work = build / f"rootfs-{image}"
if work.exists():
    shutil.rmtree(work)
for name in ["bin", "dev", "fixtures"]:
    (work / name).mkdir(parents=True, mode=0o755)
programs = [("spam-build-selftest", "init"), ("spam", "bin/spam"), ("slopsh", "bin/slopsh"), ("slopbox", "bin/slopbox")]
for name, destination in programs + ([] if slopcc else [("sandbox-probe", "bin/sandbox-probe")]):
    shutil.copyfile(build / "bin" / name, work / destination)
    (work / destination).chmod(0o755)
for command in ["cat", "chmod", "cp", "echo", "env", "ls", "mkdir", "sleep"]:
    os.symlink("slopbox", work / "bin" / command)


def source():
    """hello-1.0.tar.gz: fixed owners, modes and times, so the image is reproducible."""
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        def add(name, content=None):
            info = tarfile.TarInfo(name)
            info.mtime = 0
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            if content is None:
                info.type = tarfile.DIRTYPE
                info.mode = 0o755
                tar.addfile(info)
            else:
                info.mode = 0o644
                info.size = len(content)
                tar.addfile(info, io.BytesIO(content))
        add("hello-1.0")
        add("hello-1.0/README", b"A test source for spam build (D-133).\n")
        add("hello-1.0/hello.sh", b"echo hello\n")
    return gzip.compress(data.getvalue(), mtime=0)


ARCHIVE = source()
DIGEST = hashlib.sha256(ARCHIVE).hexdigest()
PATCH = "--- a/hello.sh\n+++ b/hello.sh\n@@ -1 +1 @@\n-echo hello\n+echo hello, patched\n"

# Each probe prints "NAME refused" when the operation fails, "NAME allowed" if not.
PROBES = [
    ("recipe", "write /recipe/planted"),
    ("bin", "write /bin/planted"),
    ("root", "write /planted"),
    ("key", "read /home/guest/key"),
    ("setuid", "setuid"),
]
# What a script must not do to its dependencies or reach of SPAM's state (D-139).
DEP_PROBES = [
    ("deps-create", "write /deps/greeter/planted"),
    ("deps-overwrite", "write /deps/greeter/share/greeter/data"),
    ("deps-chmod", "chmod /deps/greeter/bin/greet"),
    ("deps-unlink", "unlink /deps/greeter/bin/greet"),
    ("deps-mkdir", "mkdir /deps/planted"),
    ("deps-lib-create", "write /deps/greetlib/planted"),
    ("deps-lib-overwrite", "write /deps/greetlib/share/greetlib/data"),
    ("state", "read /home/guest/.local/share/spam/repositories/list.json"),
]
# The network probe records the errno (the probe's exit status): the self-test
# brings the host's loopback up first, where this connection is refused by the
# closed port (ECONNREFUSED); only the sandbox's own network namespace, whose
# loopback is down, makes it ENETUNREACH (as in the sandbox suite, D-112).
NETWORK = 'sandbox-probe connect 127.0.0.1 9 >/dev/null 2>&1; echo "network $?" >> "$p"'
SCRIPTS = {
    "hello": "\n".join([
        "# slopsh-version: 1",
        "cd /build/src/hello-1.0 || exit 3",
        'mkdir -p "$DESTDIR/bin" "$DESTDIR/share/hello" || exit 4',
        'cp hello.sh "$DESTDIR/bin/hello" || exit 5',
        'chmod 755 "$DESTDIR/bin/hello" || exit 6',
        'echo "$SPAM_OPT_GREETING $SPAM_TARGET $SOURCE_DATE_EPOCH $TZ $HOME" > "$DESTDIR/share/hello/info"',
        'p="$DESTDIR/share/hello/probes"',
        *[f'sandbox-probe {args} >/dev/null 2>&1 && echo "{name} allowed" >> "$p" || echo "{name} refused" >> "$p"'
          for name, args in PROBES],
        NETWORK,
        "env",
        "",
    ]),
    "suid": "\n".join([
        "# slopsh-version: 1",
        'cp /bin/sandbox-probe "$DESTDIR/su" || exit 3',
        'chmod 4755 "$DESTDIR/su" || exit 4',
        "",
    ]),
    "deps": "\n".join([
        "# slopsh-version: 1",
        'mkdir -p "$DESTDIR/share/app" || exit 3',
        'cat /deps/greeter/share/greeter/data > "$DESTDIR/share/app/data" || exit 4',
        'slopsh /deps/greeter/bin/greet > "$DESTDIR/share/app/greeting" || exit 5',
        'cat /deps/greetlib/share/greetlib/data > "$DESTDIR/share/app/libdata" || exit 7',
        'ls /deps > "$DESTDIR/share/app/shown" || exit 6',
        'p="$DESTDIR/share/app/probes"',
        *[f'sandbox-probe {args} >/dev/null 2>&1 && echo "{name} allowed" >> "$p" || echo "{name} refused" >> "$p"'
          for name, args in DEP_PROBES],
        "",
    ]),
    "slow": "\n".join([
        "# slopsh-version: 1",
        'echo started > "$DESTDIR/started"',
        "sleep 30",
        "",
    ]),
}
if slopcc:
    SCRIPTS = {}
    for name in ["packages", "recipes"]:
        shutil.copytree(build / "slopcc-packages" / name, work / "fixtures" / name)
    for name, part in [("packages", "tree"), ("recipes", "recipe")]:
        shutil.copytree(build / "slophello-package/build/release" / part,
                        work / "fixtures" / name / "slophello")
    shutil.copytree(build / "sloplibc-package/tree", work / "fixtures/packages/sloplibc")
    (work / "fixtures/reference").mkdir(mode=0o755)
    shutil.copy(build / "sloplibc-package/slophello", work / "fixtures/reference/slophello")
for name, script in SCRIPTS.items():
    recipe = work / "fixtures" / name
    (recipe / "sources").mkdir(parents=True, mode=0o755)
    (recipe / "sources" / "hello-1.0.tar.gz").write_bytes(ARCHIVE)
    patches = '\npatches = ["fix.patch"]' if name == "hello" else ""
    options = '\n[options]\nGREETING = "hello"\n' if name == "hello" else ""
    (recipe / "package.toml").write_text(f"""[package]
name = "{name}"
version = "1.0"
description = "spam build test recipe"
license = "MIT"
maintainer = "tests"
architecture = ["x86_64"]

[dependencies]
runtime = []
build = [{'"greeter"' if name == "deps" else ""}]
optional = []

[source]
file = "hello-1.0.tar.gz"
sha256 = "{DIGEST}"{patches}

[build]
script = "./build.sh"
{options}""")
    (recipe / "build.sh").write_text(script)
    if name == "hello":
        (recipe / "patches").mkdir(mode=0o755)
        (recipe / "patches" / "fix.patch").write_text(PATCH)
subprocess.run([sys.executable, os.environ.get("MKCPIO", root / "scripts/mkcpio.py"), work,
                build / f"{image}-initramfs.cpio", "--device", "dev/console:0600:5:1"],
               check=True)
