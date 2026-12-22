"""A changed host compiler must invalidate both the source and host copies."""
import os
from pathlib import Path
import runpy
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(dir=Path(sys.argv[1]).resolve()) as tmp:
    host = Path(tmp) / "host"
    sys.argv = ["compiler.py", tmp, "unused"]
    compiler = runpy.run_path(str(root / "rust-port/compiler.py"))
    work = compiler["work"]
    for name in ("obj/sloplibc/arch/x86_64/start.o", "lib/libsloplibc.a", "rust-port/platform.o"):
        path = work / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"fixture")
    (host / "lib/rustlib" / compiler["build_triple"] / "lib").mkdir(parents=True)
    (host / "bin").mkdir()
    rustc = host / "bin/rustc"
    os.environ["RUSTC"] = str(rustc)
    for name in ("cargo", "rustdoc"):
        (host / "bin" / name).write_bytes(b"fixture")

    def install(revision):
        rustc.write_text(f'''#!/bin/sh
case "$1" in
    --print) echo "{host}" ;;
    -vV|--version) echo "rustc 1.100.1 ({revision})" ;;
    *) exit 1 ;;
esac
''')
        rustc.chmod(0o755)
        compiler["ensure_host_sysroot"]()
        return compiler["source_key"]()

    old = install("first")
    assert old and old == install("first")
    new = install("second")
    copied = compiler["host_sysroot"] / "bin/rustc-real"
    assert new and new != old and copied.read_bytes() == rustc.read_bytes(), (
        f"source key changed: {new != old}, host copy refreshed: {copied.read_bytes() == rustc.read_bytes()}")
print("rust-bootstrap: PASS")
