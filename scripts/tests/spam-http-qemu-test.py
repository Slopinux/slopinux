#!/usr/bin/env python3
"""QEMU test of HTTP repositories (Stage 8 #10 part 2, D-118; criterion 7, HTTP half).

Makes a signed repository under BUILD/test/spam-http-qemu with the publisher
commands of the real `spam` (four role keys, `repo create`, `repo publish` of
hello 1.0.0 and 2.0.0, which need libgreet, and an `extra` package that the guest
never downloads while online), serves it with tests/spam/httpfixture.py's
RepoServer on 127.0.0.1 (an unused port) and boots the spam-http image through
scripts/run-qemu.sh with a virtio card on QEMU user networking. The guest reaches
the server as 10.0.2.2; the port and the root metadata's SHA-256 go on the kernel
command line as SPAM_HTTP_PORT and SPAM_HTTP_ROOT (words without a dot reach init's
environment). Nothing needs internet; the server listens on loopback only.

Environment: BUILD, KERNEL, PYTHON, INITRAMFS, TIMEOUT as for run-qemu.sh.
Exit status: run-qemu.sh's, or 1 if the repository could not be made or the guest
never downloaded both archives of the first install from the server.
"""
import datetime
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "spam"))
import httpfixture  # noqa: E402

build = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
spam = build / "bin/spam"
fixture = build / "bin/spam-core-fixture"
work = build / "test/spam-http-qemu"


def run(*args, stdin=None):
    result = subprocess.run([str(a) for a in args], input=stdin, capture_output=True, timeout=120)
    if result.returncode != 0:
        raise SystemExit(f"spam-http-qemu: {args[:3]} failed: {result.stderr.decode(errors='replace')}")
    return result.stdout


def date(days):
    t = datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(days=days)
    return t.strftime("%Y-%m-%dT%H:%M:%SZ")


def repository():
    """The repository directory and its root metadata's SHA-256."""
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True, mode=0o700)
    keys = work / "keys"
    keys.mkdir(mode=0o700)
    roles = ["root", "timestamp", "snapshot", "targets"]
    for role in roles:
        run(spam, "key", "generate", keys / role)
    publisher = run(fixture, "key")
    (keys / "packages.pub").write_text(publisher.hex() + "\n")
    payload = (build / "bin/slophello").read_bytes()
    archives = []
    for name, version, path, dependency in [("libgreet", "1.0.0", "lib/greet", ""), ("hello", "1.0.0", "bin/hello", "libgreet"),
                                            ("hello", "2.0.0", "bin/hello", "libgreet"), ("extra", "1.0.0", "bin/extra", "")]:
        data = run(fixture, "build", name, version, path, "", dependency, "x86_64", "755", "", "", "", f"{name} for the HTTP test",
                   stdin=payload)
        archive = work / f"{name}-{version}.slpkg"
        archive.write_bytes(data)
        archives.append(archive)
    repo = work / "repo"
    created = json.loads(run(spam, "repo", "create", repo, "--name", "web", "--json",
                             *[a for r in roles for a in ("--role-key", f"{r}={keys / r}.pub")],
                             "--expires", f"root={date(365)}", "--expires", f"targets={date(30)}",
                             "--expires", f"snapshot={date(7)}", "--expires", f"timestamp={date(1)}",
                             *[a for r in roles for a in ("--signing-key", keys / r)]))
    digest = created["root_sha256"]
    run(spam, "repo", "publish", repo, *archives, "--root-sha256", digest, "--json",
        "--publisher-key", keys / "packages.pub",
        "--expires", f"targets={date(30)}", "--expires", f"snapshot={date(7)}", "--expires", f"timestamp={date(1)}",
        *[a for r in ["targets", "snapshot", "timestamp"] for a in ("--signing-key", keys / r)])
    return repo, digest


def main() -> int:
    repo, digest = repository()
    server = httpfixture.RepoServer(repo)
    env = dict(os.environ)
    env.update({
        "QEMU_NET": "-nic user,model=virtio-net-pci",
        "APPEND_EXTRA": f"SPAM_HTTP_PORT={server.port} SPAM_HTTP_ROOT={digest}",
        "BANNER": "spam-http-selftest: PASS (",
    })
    env.setdefault("LABEL", "QEMU boot (spam-http)")
    try:
        status = subprocess.run(["sh", str(ROOT / "scripts" / "run-qemu.sh"), "test"], env=env).returncode
    finally:
        server.stop()
    paths = server.paths()
    fetched = {p for p in paths if p.endswith(".slpkg")}
    print(f"spam-http-qemu: {len(paths)} requests reached the server; archives: {', '.join(sorted(fetched)) or 'none'}")
    if status == 0 and len(fetched) < 2:
        print("spam-http-qemu: FAIL: the guest did not download the archives from the server", file=sys.stderr)
        return 1
    return status


if __name__ == "__main__":
    sys.exit(main())
