"""Read what a finished image really holds, and compare it with its report (D-251).

Nothing of scripts/image_report.py is used, and no file but the image, the report and, for
the installer, the report of the disk in it.

image_contents.py IMAGE...
  Compare each IMAGE with IMAGE.report. Any difference is an error.
"""
import gzip
import hashlib
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import mkcpio

MIB = 1024 * 1024
TYPES = {stat.S_IFDIR: "directory", stat.S_IFREG: "file", stat.S_IFLNK: "link",
         stat.S_IFIFO: "fifo", stat.S_IFCHR: "device"}


def run(*command):
    return subprocess.run([str(part) for part in command], check=True,
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout


def debugfs(image, commands, work):
    script = work / "commands"
    script.write_text("".join(f"{command}\n" for command in commands))
    return run("debugfs", "-f", script, image)


def ext4(image, work):
    """{path: (type, mode, content)} of a filesystem without unusual names."""
    found, level = {}, [""]
    while level:  # `ls -p` prints /inode/mode/uid/gid/name/size/
        listing = debugfs(image, [f'ls -p "/{path}"' for path in level], work)
        parts = re.split(r'^debugfs: ls -p "/(.*)"$', listing, flags=re.M)[1:]
        level = []
        for directory, text in zip(parts[::2], parts[1::2], strict=True):
            for mode, name in re.findall(r"^/\d+/(\d+)/\d+/\d+/([^/]+)/", text, re.M):
                path = "." if name == "." else f"{directory}/{name}".lstrip("/")
                if name == ".." or name == "." and directory:
                    continue
                mode = int(mode, 8)
                found[path] = (TYPES[stat.S_IFMT(mode)], f"{stat.S_IMODE(mode):04o}")
                if stat.S_ISDIR(mode) and name != ".":
                    level.append(path)
    files = [path for path, (kind, _) in found.items() if kind == "file"]
    debugfs(image, [f'dump "/{path}" "{work}/{n}"' for n, path in enumerate(files)], work)
    others = [path for path, (kind, _) in found.items() if kind in ("link", "device")]
    details = re.split(r"^debugfs: stat .*$", debugfs(
        image, [f'stat "/{path}"' for path in others], work), flags=re.M)[1:]
    content = {path: digest(work / str(n)) for n, path in enumerate(files)}
    long = []  # links of 60 bytes and more, whose target is in a block like the data of a file
    for path, text in zip(others, details, strict=True):
        if match := re.search(r'^Fast link dest: "(.*)"$', text, re.M):
            content[path] = match[1]
        elif found[path][0] == "link":
            long.append(path)
        else:
            numbers = re.search(r"^Device major/minor number: (\d+):(\d+)", text, re.M)
            content[path] = ":".join(str(int(number)) for number in numbers.groups())
    debugfs(image, [f'dump "/{path}" "{work}/link-{n}"' for n, path in enumerate(long)], work)
    content |= {path: (work / f"link-{n}").read_text() for n, path in enumerate(long)}
    return {path: (*entry, content.get(path, "-")) for path, entry in found.items()}


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def cpio(archive):
    found = {}
    for name, mode, _, _, _, _, device, data in mkcpio.iter_archive(str(archive)):
        content = {stat.S_IFREG: hashlib.sha256(data).hexdigest(), stat.S_IFLNK: os.fsdecode(data),
                   stat.S_IFCHR: "%d:%d" % device}.get(stat.S_IFMT(mode), "-")
        found[name] = (TYPES[stat.S_IFMT(mode)], f"{stat.S_IMODE(mode):04o}", content)
    return found


def directory(top, modes=True):
    """What was extracted to a directory. FAT has no modes."""
    found = {}
    for path in [top, *top.rglob("*")]:
        mode = path.lstat().st_mode
        found[path.relative_to(top).as_posix()] = (
            TYPES[stat.S_IFMT(mode)], f"{stat.S_IMODE(mode):04o}" if modes else "-",
            digest(path) if path.is_file() else "-")
    return found


def boot_program(image, offset):
    """Whether the FAT partition there has a program in its boot sector or in the copy of it (D-294)."""
    with open(image, "rb") as file:
        file.seek(offset)
        sectors = file.read(64 * 512)
    copy = int.from_bytes(sectors[50:52], "little") * 512
    if not copy or sectors[510:512] != b"\x55\xaa" or sectors[:512] != sectors[copy:copy + 512]:
        raise AssertionError(f"{image} has no boot sector with a copy at {offset}")
    return any(sectors[90:510])


def contents(image, name, disk=None):
    """{path in the report: (type, mode, content)} of the image, which is called `name`. The
    template of the disk in the installer is written to the file `disk`."""
    with tempfile.TemporaryDirectory(dir=image.parent) as directory_name:
        work = Path(directory_name)
        parts = {}
        if name.endswith(".iso"):
            run("xorriso", "-osirrox", "on", "-indev", image, "-extract", "/", work / "iso")
            parts["iso"] = directory(work / "iso")
            for path in (work / "iso").rglob("*"):
                path.chmod(path.stat().st_mode | stat.S_IWUSR)  # so that it can be removed
            fat = work / "iso/esp.img"
        else:
            offset = 65 * MIB if name == "slopinux.img" else 0
            root = work / "root.ext4"
            run("dd", f"if={image}", f"of={root}", "bs=1M", f"skip={offset // MIB}",
                "conv=sparse")
            (work / "files").mkdir()
            parts["root"] = ext4(root, work / "files")
            fat = f"{image}@@1M" if offset else None
        if fat:
            (work / "esp").mkdir()
            run("mcopy", "-s", "-i", fat, "::/*", work / "esp")
            parts["esp"] = directory(work / "esp", modes=False)
            if boot_program(*((image, MIB) if fat == f"{image}@@1M" else (fat, 0))):
                raise AssertionError(f"{name} has a program in the boot sector of its FAT partition")
        if name.endswith(".iso"):
            with gzip.open(work / "esp/initrd.gz") as packed:
                (work / "initrd").write_bytes(packed.read())
            parts["initrd"] = cpio(work / "initrd")
            if disk and "media/disk.img" in parts["initrd"]:
                disk.write_bytes(next(entry[-1] for entry in mkcpio.iter_archive(
                    str(work / "initrd")) if entry[0] == "media/disk.img"))
    return {part if path == "." else f"{part}/{path}": entry
            for part, entries in parts.items() for path, entry in entries.items()}


def read(report):
    """{path: {column: value}} of a report, and its text above the table."""
    lines = Path(report).read_text().splitlines()
    head = [line for line in lines if line.startswith("#")]
    names, *rows = (line.split("\t") for line in lines[len(head):])
    if rows != sorted(rows) or len({row[0] for row in rows}) != len(rows):
        raise AssertionError(f"{report} is not sorted, or has a path twice")
    return {row[0]: dict(zip(names[1:], row[1:], strict=True)) for row in rows}, "\n".join(head)


def differences(image, report, name=None):
    """What is wrong in the report of an image, as lines of text. name: what the image is
    called, if its report has another name."""
    image, report = Path(image), Path(report)
    name = name or report.name.removesuffix(".report")
    rows, head = read(report)
    with tempfile.TemporaryDirectory(dir=image.parent) as work:
        disk = Path(work, "disk.img")
        found = contents(image, name, disk)
        wrong = disk_differences(disk, rows, report.with_name(f"{name}.disk.report")) \
            if disk.exists() else []
    if f"\n# image SHA-256: {digest(image)}\n" not in head:
        wrong.insert(0, "the image's SHA-256")
    for path in sorted(rows.keys() | found.keys()):
        row = rows.get(path)
        entry = row and (row["TYPE"], row["MODE"], row["CONTENT"])
        if entry != found.get(path):
            wrong.append(f"{path}: report {entry}, image {found.get(path)}")
    return wrong


def disk_differences(disk, rows, report):
    """The same for the template of the disk in the installer, whose own report has these rows.
    They must name the template's report, which must be there and be right for exactly this one."""
    row = rows.get("initrd/media/disk.img")
    if not row or not row["SOURCE"].endswith(f" {report.name}"):
        return [f"initrd/media/disk.img: the report does not name {report.name}"]
    if not report.is_file():
        return [f"{report.name} is missing"]
    return [f"{report.name}: {line}" for line in differences(disk, report, "slopinux.img")]


if __name__ == "__main__":
    sys.exit("\n".join(line for path in sys.argv[1:]
                       for line in differences(path, f"{path}.report")) or 0)
