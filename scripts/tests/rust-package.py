"""Exercise the package policy without building a compiler or installing anything."""
import gzip
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
policy = runpy.run_path(str(root / "scripts/rust-package-audit.py"))
build = Path(sys.argv[1]).resolve()
tmp = tempfile.TemporaryDirectory(dir=build)
work = Path(tmp.name)
tree = work / "payload"
lib = tree / policy["ABI_LIB"]
native = tree / policy["ABI_SELF"]
licenses = tree / policy["NOTICE_DIR"]
for d in (tree / "bin", native, licenses):
    d.mkdir(parents=True)
for d in tree.rglob("*"):
    d.chmod(0o755)
for tool in policy["TOOLS"]:
    shutil.copyfile(build / "bin/slophello", tree / "bin" / tool)
    (tree / "bin" / tool).chmod(0o755)
for name in policy["LICENSES"]:
    (licenses / name).write_text("fixture\n")
subprocess.run(["as", "-o", native / "start.o"], input=b".text\nret\n", check=True)
shutil.copyfile(native / "start.o", native / "platform.o")
subprocess.run(["ar", "rcs", native / "libsloplibc.a", native / "start.o"], check=True)
for crate in policy["STD_CRATES"]:
    stem = lib / f"lib{crate}-0123456789abcdef"
    shutil.copyfile(native / "libsloplibc.a", stem.with_suffix(".rlib"))
    stem.with_suffix(".rmeta").write_bytes(gzip.compress(b"rust\0\0\0fixture"))
for d in (lib, native, licenses):
    for path in d.iterdir():
        if path.is_file():
            path.chmod(0o644)


def check(expected=None):
    errors = policy["Audit"](tree).run()
    if (expected is None and errors) or (expected and expected not in {e[0] for e in errors}):
        sys.exit(f"expected {expected}, got {errors}")


check()
for path in ("bin/extra", "lib/libc.so.6", "lib/crt1.o", policy["ABI_LIB"] + "/libevil-0123456789abcdef.rlib"):
    shutil.copyfile(sys.executable, tree / path)
    check("E_PATH")
    (tree / path).unlink()
exe = tree / "bin/rustc"
exe.chmod(0o4755)
check("E_MODE")
exe.chmod(0o755)
(work / "rustc.map").write_text("LOAD /usr/lib/libc.a\n")
(work / "compiler-crates.txt").write_text("rustc_driver/rustc_driver\n")
try:
    policy["audit_link"](work, "rustc", exe)
except ValueError as exc:
    if "forbidden link input" not in str(exc):
        raise
else:
    sys.exit("host archive passed link audit")
print("rust-package policy: PASS")
