#!/usr/bin/env python3
"""Copy kernel modules, with their dependencies, for a QEMU test image (D-071).

Usage: kernel-module.py [--select] KERNEL OUTDIR MODULE...

--select updates OUTDIR/selected-kernel only when the selected kernel, release,
module directory, requested drivers, selected module contents or dependency metadata
change. This host-only stamp makes switching
to an older-dated kernel invalidate the staged modules and their dependent images.

KERNEL is the bzImage the image boots; its release (the first word of its version
string, scripts/kernel-version.py) selects MODULES_ROOT/<release> (MODULES_ROOT
defaults to /usr/lib/modules, then /lib/modules). Each MODULE is a name such as
virtio_net. Its dependencies are taken from that release's modules.dep, so the
modules match the kernel that loads them.

Every module is decompressed (.zst, .xz, .gz or none) and written to OUTDIR/NAME.ko;
OUTDIR/load-order lists the file names, dependencies first, one per line. Built-in
drivers from modules.builtin are skipped; a fully built-in setup has an empty list.
A module must be an x86_64 ELF relocatable file. The kernel modules are part of the Linux
kernel, the one pre-existing component a Slopinux image may contain (AGENTS.md §3).

Exit status: 0 on success; 1 if a module, modules.dep or the kernel release cannot
be found or a file is malformed; 2 on usage errors.
"""

from __future__ import annotations  # list[str] annotations on Python 3.8

import gzip
import hashlib
import importlib.util
import json
import lzma
import os
import sys
from pathlib import Path

# kernel-version.py has a dash in its name, so it is loaded by path.
_spec = importlib.util.spec_from_file_location(
    "kernel_version", Path(__file__).resolve().parent / "kernel-version.py")
kernel_version_mod = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(kernel_version_mod)  # type: ignore[union-attr]

MAX_MODULE = 64 * 1024 * 1024
MAX_DEPTH = 32
ELF_HEADER = b"\x7fELF\x02\x01"  # 64-bit, little-endian
ET_REL = 1
EM_X86_64 = 62


class ModuleError(Exception):
    pass


def release_of(kernel: Path) -> str:
    with kernel.open("rb") as stream:
        data = stream.read(kernel_version_mod.HEADER_BYTES)
    try:
        version = kernel_version_mod.kernel_version(data)
    except ValueError as exc:
        raise ModuleError(f"{kernel}: cannot read the kernel version: {exc}") from exc
    release = version.split()[0] if version.split() else ""
    if not release or "/" in release or release.startswith("."):
        raise ModuleError(f"{kernel}: unusable kernel release {release!r}")
    return release


def module_dir(release: str) -> Path:
    roots = [os.environ["MODULES_ROOT"]] if os.environ.get("MODULES_ROOT") else \
        ["/usr/lib/modules", "/lib/modules"]
    for root in roots:
        candidate = Path(root) / release
        if any((candidate / name).is_file() for name in ("modules.dep", "modules.builtin")):
            return candidate
    raise ModuleError(f"no modules.dep or modules.builtin for kernel {release} under {', '.join(roots)}")


def stem(path: str) -> str:
    name = path.rsplit("/", 1)[-1]
    for suffix in (".zst", ".xz", ".gz"):
        if name.endswith(suffix):
            name = name[: -len(suffix)]
    if not name.endswith(".ko"):
        raise ModuleError(f"{path}: not a .ko file")
    return name[:-3]


def read_deps(moddir: Path) -> dict[str, tuple[str, list[str]]]:
    """Map module name (with '-' as '_') to (relative path, dependency paths)."""
    deps: dict[str, tuple[str, list[str]]] = {}
    depfile = moddir / "modules.dep"
    lines = depfile.read_text().splitlines() if depfile.is_file() else []
    for number, line in enumerate(lines, 1):
        if not line.strip():
            continue
        if ":" not in line:
            raise ModuleError(f"modules.dep:{number}: no ':'")
        path, rest = line.split(":", 1)
        path = path.strip()
        if path.startswith("/") or ".." in path.split("/"):
            raise ModuleError(f"modules.dep:{number}: unsafe path {path!r}")
        deps[stem(path).replace("-", "_")] = (path, rest.split())
    return deps


def read_builtins(moddir: Path) -> set[str]:
    """Built-in drivers are present in the kernel and need no staged .ko file."""
    path = moddir / "modules.builtin"
    builtins: set[str] = set()
    if path.is_file():
        for number, line in enumerate(path.read_text().splitlines(), 1):
            name = line.strip()
            if not name:
                continue
            if name.startswith("/") or ".." in name.split("/"):
                raise ModuleError(f"modules.builtin:{number}: unsafe path {name!r}")
            builtins.add(stem(name).replace("-", "_"))
    return builtins


def load_order(names: list[str], deps: dict[str, tuple[str, list[str]]],
               builtins: set[str]) -> list[str]:
    order: list[str] = []
    active: set[str] = set()

    def visit(name: str, depth: int) -> None:
        key = name.replace("-", "_")
        if key in builtins:
            return
        if key not in deps:
            raise ModuleError(f"module {name} is in neither modules.dep nor modules.builtin")
        if key in order:
            return
        if key in active or depth > MAX_DEPTH:
            raise ModuleError(f"module {name}: dependency loop in modules.dep")
        active.add(key)
        for dep in deps[key][1]:
            visit(stem(dep), depth + 1)
        active.discard(key)
        order.append(key)

    for name in names:
        visit(name, 0)
    return order


def decompress(path: Path) -> bytes:
    raw = path.read_bytes()
    if path.suffix == ".zst":
        try:
            from compression import zstd  # Python 3.14
        except ImportError as exc:
            raise ModuleError(f"{path}: decompressing .zst needs Python 3.14 "
                              "(compression.zstd)") from exc
        data = zstd.decompress(raw)
    elif path.suffix == ".xz":
        data = lzma.decompress(raw)
    elif path.suffix == ".gz":
        data = gzip.decompress(raw)
    else:
        data = raw
    if len(data) > MAX_MODULE:
        raise ModuleError(f"{path}: larger than {MAX_MODULE} bytes")
    if (len(data) < 64 or data[:6] != ELF_HEADER or
            int.from_bytes(data[16:18], "little") != ET_REL or
            int.from_bytes(data[18:20], "little") != EM_X86_64):
        raise ModuleError(f"{path}: not an x86_64 ELF relocatable file")
    return data


def digest(path: Path) -> str:
    """Fingerprint source bytes, including compressed modules, without trusting mtimes."""
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(65536), b""):
            result.update(block)
    return result.hexdigest()


def main(argv: list[str]) -> int:
    select = len(argv) > 1 and argv[1] == "--select"
    if select:
        argv = [argv[0], *argv[2:]]
    if len(argv) < 4:
        print("usage: kernel-module.py [--select] KERNEL OUTDIR MODULE...", file=sys.stderr)
        return 2
    kernel, outdir, names = Path(argv[1]), Path(argv[2]), argv[3:]
    for name in names:
        if not name or not all(c.isalnum() or c in "_-" for c in name):
            print(f"kernel-module: bad module name {name!r}", file=sys.stderr)
            return 2
    try:
        release = release_of(kernel)
        moddir = module_dir(release)
        deps = read_deps(moddir)
        order = load_order(names, deps, read_builtins(moddir))
        if select:
            metadata = {name: digest(moddir / name) if (moddir / name).is_file() else None
                        for name in ("modules.dep", "modules.builtin")}
            modules = {deps[key][0]: digest(moddir / deps[key][0]) for key in order}
            selection = json.dumps({"kernel": str(kernel.resolve()), "release": release,
                                    "module_dir": str(moddir.resolve()), "drivers": names,
                                    "metadata": metadata, "modules": modules},
                                   sort_keys=True) + "\n"
            outdir.mkdir(parents=True, exist_ok=True)
            stamp = outdir / "selected-kernel"
            if not stamp.is_file() or stamp.read_text() != selection:
                stamp.write_text(selection)
            return 0
        outdir.mkdir(parents=True, exist_ok=True)
        for old in outdir.glob("*.ko"):
            old.unlink()
        for key in order:
            data = decompress(moddir / deps[key][0])
            (outdir / f"{key}.ko").write_bytes(data)
        (outdir / "load-order").write_text("".join(f"{key}.ko\n" for key in order))
    except (ModuleError, OSError) as exc:
        print(f"kernel-module: {exc}", file=sys.stderr)
        return 1
    print(f"kernel-module: {' '.join(order)} from {moddir}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
