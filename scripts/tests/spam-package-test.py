#!/usr/bin/env python3
"""Container layout oracle and extraction checks, confined to BUILD/test."""
import gzip
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import time

root = Path(__file__).resolve().parents[2]
build = Path(os.environ.get("BUILD", root / "build")).resolve()
probe = build / "bin/spam-package"
scratch = build / "test/spam-package"
if scratch.exists():
    shutil.rmtree(scratch)
scratch.mkdir(parents=True)
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
report = reports / f"spam-package-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}-{os.getpid()}.txt"
checks = 0


def run(mode, data=b"", ok=True, cwd=scratch):
    global checks
    result = subprocess.run([probe, mode], input=data, capture_output=True, cwd=cwd, timeout=10)
    checks += 1
    assert result.returncode == (0 if ok else 1), (mode, result.returncode, result.stderr)
    return result.stdout


try:
    package = run("fixture")
    assert package == run("fixture")
    assert package[:16] == b"SLPKG\0\r\n\x01\0\0\0\0\0\0\0"
    n = int.from_bytes(package[16:24], "little")
    length = int.from_bytes(package[24:32], "little")
    assert 32+n+length+64 == len(package)
    index = json.loads(package[32:32+n])
    assert list(index) == ["files", "package"]
    payload = package[32+n:-64]
    cursor = 0
    for entry in index["files"]:
        if entry["kind"] == "file":
            assert entry["offset"] == cursor
            packed = payload[cursor:cursor+entry["length"]]
            plain = gzip.decompress(packed)
            assert len(plain) == entry["size"]
            assert hashlib.sha256(plain).hexdigest() == entry["sha256"]
            cursor += entry["length"]
    assert cursor == len(payload)
    run("verify", package)
    # Check every byte's single-bit mutation through the COMPLETE extract path.
    # The current directory must remain entirely unchanged on every refusal.
    for i in range(len(package)):
        bad = bytearray(package); bad[i] ^= 1
        run("extract", bad, False)
        assert list(scratch.iterdir()) == [], f"tampered byte {i} touched disk"
    # An inherited setgid bit must not survive on the private package root.
    scratch.chmod(0o2700)
    for mask in [0o000, 0o077]:
        previous = os.umask(mask)
        try:
            run("extract", package)
        finally:
            os.umask(previous)
        out = scratch / "out"
        assert stat.S_IMODE(out.stat().st_mode) == 0o700
        assert stat.S_IMODE((out / "bin").stat().st_mode) == 0o755
        assert stat.S_IMODE((out / "bin/hello").stat().st_mode) == 0o755
        assert stat.S_IMODE((out / "empty").stat().st_mode) == 0o600
        assert (out / "bin/hello").read_bytes() == b"hello from package\n"
        assert (out / "bin/link").read_bytes() == b"hello from package\n"
        assert os.readlink(out / "bin/link") == "../bin/hello"
        assert (out / "empty").read_bytes() == b""
        run("extract", package, False)  # Existing destination is never merged.
        assert (out / "bin/hello").read_bytes() == b"hello from package\n"
        shutil.rmtree(out)
    outside = scratch / "outside"
    outside.mkdir()
    marker = outside / "sentinel"; marker.write_bytes(b"unchanged")
    (scratch / "out").symlink_to(outside, target_is_directory=True)
    run("extract", package, False)
    assert list(outside.iterdir()) == [marker] and marker.read_bytes() == b"unchanged"
    report.write_text(f"test: spam-package\nresult: PASS\nchecks: {checks}\n"
                      "independent checks: header, JSON index, per-file gzip, SHA-256, modes, links\n"
                      "tamper: each package byte, no disk changes\n")
    print(f"spam-package: PASS ({checks} checks); report: {report}")
except Exception as error:
    report.write_text(f"test: spam-package\nresult: FAIL\nchecks: {checks}\nerror: {error}\n")
    raise
