#!/usr/bin/env python3
"""Write a reproducible newc cpio archive from a root directory.

Usage:
    mkcpio.py ROOT ARCHIVE [--device PATH:MODE:MAJOR:MINOR]... [--owner PATH:UID:GID]...
    mkcpio.py --list ARCHIVE
    mkcpio.py --extract ARCHIVE DIRECTORY

The archive is deterministic: entries are sorted bytewise, inode numbers are assigned in
that order, uid/gid are 0 unless set with --owner, and every mtime is SOURCE_DATE_EPOCH
(default 0). A device node can be added without creating one on the build host with
--device; PATH is relative to ROOT and its parent directory must already exist in the
tree. --owner changes the uid and gid of an existing archive entry; PATH is relative to
ROOT, and UID and GID are decimal 32-bit numbers. Symlinks are stored as links, never
followed. ARCHITECTURE.md §8 and DECISIONS.md D-020 describe the format.
"""

import os
import stat
import struct
import sys

NEWC_MAGIC = b"070701"
HEADER_SIZE = 110
TRAILER = b"TRAILER!!!"
BLOCK = 512


class FormatError(Exception):
    pass


def fail(message):
    print(f"mkcpio: {message}", file=sys.stderr)
    raise SystemExit(2)


def u32(value):
    return struct.pack("<I", value)


def cstr(name):
    return name.encode("utf-8") + b"\0"


def archive_path(name):
    """Return a safe relative archive path, or None."""
    if not name or name.startswith("/") or name == ".." or name.startswith("../"):
        return None
    if name == ".":
        return name
    parts = name.split("/")
    if any(part in ("", ".", "..") for part in parts):
        return None
    return name


def add_entry(entries, name, mode, data, rdev=0, mtime=0, uid=0, gid=0):
    entries.append(
        {
            "name": name,
            "mode": mode,
            "data": data,
            "rdev": rdev,
            "mtime": mtime,
            "uid": uid,
            "gid": gid,
        }
    )


def collect(root, devices, epoch):
    entries = []
    seen = set()

    def add(name, mode, data, rdev):
        if name in seen:
            fail(f"duplicate archive entry: {name}")
        seen.add(name)
        add_entry(entries, name, mode, data, rdev, epoch)

    def walk(directory, prefix):
        try:
            children = sorted(os.scandir(directory), key=lambda e: os.fsencode(e.name))
        except OSError as exc:
            fail(f"cannot read {directory}: {exc}")
        for child in children:
            name = f"{prefix}{child.name}"
            try:
                st = child.stat(follow_symlinks=False)
            except OSError as exc:
                fail(f"cannot stat {child.path}: {exc}")
            if stat.S_ISDIR(st.st_mode):
                add(name, stat.S_IFDIR | (st.st_mode & 0o7777), b"", 0)
                walk(child.path, name + "/")
            elif stat.S_ISLNK(st.st_mode):
                try:
                    target = os.readlink(child.path)
                except OSError as exc:
                    fail(f"cannot read link {child.path}: {exc}")
                add(name, stat.S_IFLNK | 0o777, os.fsencode(target), 0)
            elif stat.S_ISREG(st.st_mode):
                try:
                    fd = os.open(child.path, os.O_RDONLY | os.O_NOFOLLOW)
                    try:
                        data = b""
                        while True:
                            chunk = os.read(fd, 65536)
                            if not chunk:
                                break
                            data += chunk
                    finally:
                        os.close(fd)
                except OSError as exc:
                    fail(f"cannot read {child.path}: {exc}")
                add(name, stat.S_IFREG | (st.st_mode & 0o7777), data, 0)
            elif stat.S_ISCHR(st.st_mode) or stat.S_ISBLK(st.st_mode):
                # Only possible when the build runs as root; --device is the normal path.
                if stat.S_ISCHR(st.st_mode):
                    mode = stat.S_IFCHR
                else:
                    mode = stat.S_IFBLK
                add(name, mode | (st.st_mode & 0o7777), b"", st.st_rdev)
            elif stat.S_ISFIFO(st.st_mode) or stat.S_ISSOCK(st.st_mode):
                fail(f"unsupported special file in rootfs: {child.path}")
            else:
                fail(f"unsupported file type in rootfs: {child.path}")

    root_stat = os.stat(root)
    if not stat.S_ISDIR(root_stat.st_mode):
        fail(f"root is not a directory: {root}")
    add(".", stat.S_IFDIR | (root_stat.st_mode & 0o7777), b"", 0)
    walk(root, "")
    for path, mode, major, minor in devices:
        name = archive_path(path)
        if name is None:
            fail(f"invalid --device path: {path!r}")
        if name in seen:
            fail(f"duplicate --device entry: {path}")
        parent = name.rsplit("/", 1)[0] if "/" in name else None
        if parent is not None:
            parent_mode = None
            for entry in entries:
                if entry["name"] == parent:
                    parent_mode = entry["mode"]
                    break
            if parent_mode is None or not stat.S_ISDIR(parent_mode):
                fail(f"--device parent directory is not in the archive: {parent}")
        seen.add(name)
        add_entry(
            entries,
            name,
            stat.S_IFCHR | mode,
            b"",
            os.makedev(major, minor),
            epoch,
        )
    entries.sort(key=lambda entry: entry["name"].encode("utf-8", "surrogateescape"))
    return entries


def write_header(entry, ino):
    name = cstr(entry["name"])
    data = entry["data"]
    rdev = entry["rdev"]
    rdev_major = os.major(rdev)
    rdev_minor = os.minor(rdev)
    if entry["mode"] & stat.S_IFDIR:
        nlink = 2
    else:
        nlink = 1
    fields = [
        ino,
        entry["mode"],
        entry["uid"],
        entry["gid"],
        nlink,
        entry["mtime"],
        len(data),
        0,  # devmajor
        0,  # devminor
        rdev_major,
        rdev_minor,
        len(name),
        0,  # check
    ]
    header = NEWC_MAGIC + b"".join(f"{value:08X}".encode("ascii") for value in fields)
    assert len(header) == HEADER_SIZE, len(header)
    return header, name, data


def write_archive(entries, archive, epoch):
    out = bytearray()
    for ino, entry in enumerate(entries, start=1):
        header, name, data = write_header(entry, ino)
        out += header
        out += name
        out += b"\0" * (-len(out) % 4)
        out += data
        out += b"\0" * (-len(out) % 4)
    trailer = {
        "name": TRAILER.decode("ascii"),
        "mode": 0,
        "data": b"",
        "rdev": 0,
        "uid": 0,
        "gid": 0,
        "mtime": epoch,
    }
    header, name, data = write_header(trailer, len(entries) + 1)
    out += header + name
    out += b"\0" * (-len(out) % 4)
    out += data
    out += b"\0" * (-len(out) % 4)
    out += b"\0" * (-len(out) % BLOCK)
    tmp = archive + f".tmp.{os.getpid()}"
    try:
        with open(tmp, "wb") as stream:
            stream.write(out)
        os.replace(tmp, archive)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def iter_archive(archive):
    with open(archive, "rb") as stream:
        data = stream.read()
    pos = 0
    while True:
        if pos + HEADER_SIZE > len(data):
            raise FormatError("truncated header")
        header = data[pos : pos + HEADER_SIZE]
        if header[:6] != NEWC_MAGIC:
            raise FormatError("bad newc magic")
        try:
            fields = [int(header[6 + i * 8 : 14 + i * 8], 16) for i in range(13)]
        except ValueError as exc:
            raise FormatError("bad header field") from exc
        ino, mode, uid, gid, nlink, mtime, size = fields[:7]
        rdev_major, rdev_minor = fields[9], fields[10]
        namesize = fields[11]
        pos += HEADER_SIZE
        if namesize == 0 or pos + namesize > len(data):
            raise FormatError("bad name size")
        raw_name = data[pos : pos + namesize]
        if raw_name[-1:] != b"\0" or b"\0" in raw_name[:-1]:
            raise FormatError("bad name")
        name = raw_name[:-1].decode("utf-8", "surrogateescape")
        pos += namesize
        pos = (pos + 3) & ~3
        if pos + size > len(data):
            raise FormatError("truncated data")
        payload = data[pos : pos + size]
        pos += size
        pos = (pos + 3) & ~3
        if name == TRAILER.decode("ascii"):
            break
        if name == "" or archive_path(name) is None:
            raise FormatError(f"unsafe archive name: {name!r}")
        yield name, mode, uid, gid, mtime, size, (rdev_major, rdev_minor), payload


def list_archive(archive):
    for name, mode, uid, gid, mtime, size, (rdev_major, rdev_minor), payload in iter_archive(
        archive
    ):
        target = payload.decode("utf-8", "surrogateescape") if stat.S_ISLNK(mode) else ""
        print(
            f"{name}\t{mode:o}\t{uid}\t{gid}\t{mtime}\t{size}\t{rdev_major}\t{rdev_minor}\t{target}"
        )


def safe_parent(destination, name):
    """Create missing parent directories, refusing any symlink component."""
    if name == ".":
        return
    current = destination
    for part in name.split("/")[:-1]:
        current = os.path.join(current, part)
        try:
            st = os.lstat(current)
        except FileNotFoundError:
            os.mkdir(current, 0o755)
            continue
        if stat.S_ISLNK(st.st_mode):
            raise FormatError(f"archive path goes through a symlink: {name}")
        if not stat.S_ISDIR(st.st_mode):
            raise FormatError(f"archive parent is not a directory: {name}")


def extract_archive(archive, destination):
    """Extract regular files, directories and symlinks; device nodes are skipped.

    Non-symlink entries are created first. Symlinks come last and every parent component
    is checked with lstat, so an archive cannot write through a link it just created.
    """
    os.makedirs(destination, exist_ok=True)
    entries = list(iter_archive(archive))
    for name, mode, uid, gid, mtime, size, rdev, payload in entries:
        del uid, gid, mtime, size, rdev
        if stat.S_ISLNK(mode):
            continue
        path = destination if name == "." else os.path.join(destination,
                                                            *name.split("/"))
        safe_parent(destination, name)
        if stat.S_ISDIR(mode):
            if os.path.lexists(path):
                st = os.lstat(path)
                if stat.S_ISLNK(st.st_mode) or not stat.S_ISDIR(st.st_mode):
                    raise FormatError(f"archive directory conflicts with an entry: {name}")
            else:
                os.mkdir(path, mode & 0o7777)
            os.chmod(path, mode & 0o7777)
        elif stat.S_ISREG(mode):
            if os.path.lexists(path):
                st = os.lstat(path)
                if stat.S_ISDIR(st.st_mode):
                    raise FormatError(f"archive file conflicts with a directory: {name}")
                os.unlink(path)
            fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                         0o600)
            try:
                view = memoryview(payload)
                while view:
                    written = os.write(fd, view)
                    view = view[written:]
            finally:
                os.close(fd)
            os.chmod(path, mode & 0o7777)
        elif stat.S_ISCHR(mode) or stat.S_ISBLK(mode):
            # Extraction is for tests and runs unprivileged; metadata remains in --list.
            continue
        else:
            raise FormatError(f"unsupported archive entry type: {name}")

    for name, mode, uid, gid, mtime, size, rdev, payload in entries:
        del uid, gid, mtime, size, rdev
        if not stat.S_ISLNK(mode):
            continue
        path = os.path.join(destination, *name.split("/"))
        safe_parent(destination, name)
        if os.path.lexists(path):
            raise FormatError(f"archive symlink conflicts with an entry: {name}")
        target = payload.decode("utf-8", "surrogateescape")
        os.symlink(target, path)

def parse_device(value, epoch):
    parts = value.split(":")
    if len(parts) != 4:
        fail(f"--device wants PATH:MODE:MAJOR:MINOR, got {value!r}")
    path = parts[0]
    try:
        mode = int(parts[1], 8)
        major = int(parts[2], 0)
        minor = int(parts[3], 0)
    except ValueError:
        fail(f"invalid --device numbers: {value!r}")
    if mode < 0 or mode > 0o7777:
        fail(f"--device mode out of range: {parts[1]!r}")
    if major < 0 or minor < 0:
        fail(f"--device number out of range: {value!r}")
    return path, mode, major, minor


def parse_owner(value):
    parts = value.split(":")
    if len(parts) != 3:
        fail(f"--owner wants PATH:UID:GID, got {value!r}")
    path, uid_text, gid_text = parts
    if archive_path(path) is None:
        fail(f"invalid --owner path: {path!r}")
    numbers = []
    for label, text in (("uid", uid_text), ("gid", gid_text)):
        if not text or any(c < "0" or c > "9" for c in text):
            fail(f"--owner {label} must be a decimal number: {value!r}")
        number = int(text, 10)
        if number > 0xFFFFFFFF:
            fail(f"--owner {label} out of 32-bit range: {value!r}")
        numbers.append(number)
    return path, numbers[0], numbers[1]


def apply_owners(entries, owners):
    by_name = {entry["name"]: entry for entry in entries}
    assigned = set()
    for path, uid, gid in owners:
        if path in assigned:
            fail(f"duplicate --owner entry: {path}")
        entry = by_name.get(path)
        if entry is None:
            fail(f"--owner entry is not in the archive: {path}")
        assigned.add(path)
        entry["uid"] = uid
        entry["gid"] = gid


def main(argv):
    if len(argv) == 3 and argv[1] == "--list":
        try:
            list_archive(argv[2])
        except (OSError, FormatError) as exc:
            fail(str(exc))
        return 0
    if len(argv) == 4 and argv[1] == "--extract":
        try:
            extract_archive(argv[2], argv[3])
        except (OSError, FormatError) as exc:
            fail(str(exc))
        return 0
    if len(argv) < 3:
        fail("usage: mkcpio.py ROOT ARCHIVE [--device PATH:MODE:MAJOR:MINOR]... "
             "[--owner PATH:UID:GID]...")
    root, archive = argv[1], argv[2]
    if not os.path.isdir(root):
        fail(f"root is not a directory: {root}")
    try:
        epoch = int(os.environ.get("SOURCE_DATE_EPOCH", "0"))
    except ValueError:
        fail("SOURCE_DATE_EPOCH must be an integer")
    if epoch < 0:
        fail("SOURCE_DATE_EPOCH must not be negative")
    devices = []
    owners = []
    rest = argv[3:]
    while rest:
        option = rest.pop(0)
        if not rest:
            fail(f"unexpected argument: {option}")
        if option == "--device":
            devices.append(parse_device(rest.pop(0), epoch))
        elif option == "--owner":
            owners.append(parse_owner(rest.pop(0)))
        else:
            fail(f"unexpected argument: {option}")
    entries = collect(root, devices, epoch)
    apply_owners(entries, owners)
    write_archive(entries, archive, epoch)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
