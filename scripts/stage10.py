"""Rootless builder of the Stage 6 image and the x86-64 UEFI media. Never open a host disk
as output."""
import errno
import gzip
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import stat
from typing import NamedTuple

import base_packages
import file_set
import mkcpio
from image_report import Profile, Report, digest, renamed

# config/slop and make-disk-image.sh are read from here. locked_image.py puts its copies here.
ROOT = Path(__file__).resolve().parents[1]
MIB = 1024 * 1024
FAT_EPOCH = 315532800  # 1980-01-01 UTC


def run(*args):
    subprocess.run(args, check=True, env=dict(os.environ, TZ="UTC", SOURCE_DATE_EPOCH="0"))


def copy_file(source, destination, mode):
    shutil.copyfile(source, destination)
    destination.chmod(mode)


# ---------------------------------------------------------------------------
# The root tree of the Stage 6 image, the disk (which the installer carries) and Live
# (D-247). Paths are those in the image; sources are below config/slop.

class Image(NamedTuple):
    """What one image has that another has not."""
    init: str        # the program that is /init
    programs: str    # in /bin
    units: tuple     # copied to services/available and enabled
    overlay: str = ""  # a directory whose files are copied to the same paths
    files: dict = {}   # path: source
    text: dict = {}    # path: text after the file's own, or alone if it has none
    fifos: tuple = ()
    modes: dict = {}   # path: mode, where it is not that of MODES or the default
    kernel_modules: bool = False


class Placed(NamedTuple):
    """A regular file of a tree. Its bytes are those of the source plus Image.text."""
    path: str
    source: Path | None
    mode: int
    program: bool
    text: bool  # there is some in Image.text


UNITS = "etc/slop/services"
BASE_PROGRAMS = "slopctl sloplogd sloplog slopbox slopsh getty login passwd slopuser"
SLOPBOX_LINKS = """
    base64 cat chmod chown cp cut date df dmesg echo env find grep head hexdump id kill ln ls
    mkdir mount mv printf ps pwd readlink rm rmdir seq sleep sort stat strings tail tee touch
    umount uname uniq wc whoami xxd""".split()
DIRECTORIES = ("bin", "dev", "proc", "sys", "run", "tmp", "home", "root", "var/log/slop",
               "var/lib/slop", UNITS + "/available", UNITS + "/enabled")
# Directories and programs are 0755 and other files 0644, except:
MODES = {"root": 0o700, "tmp": 0o1777, "var/log/slop": 0o700, "var/lib/slop": 0o700,
         "etc/shadow": 0o600}
ROOT_ACCOUNT = {"etc/passwd": "root:x:0:0:root:/root:/bin/slopsh\n",
                "etc/group": "root:x:0:\n",
                "etc/shadow": "root:!:19000:0:99999:7:::\n"}

STAGE6 = Image(
    init="slopinit",
    programs=BASE_PROGRAMS + " stage6-journal-record stage6-crash-writer",  # two test programs
    units=("services-stage6/available/logger.conf", "services-stage6/available/getty.conf",
           "services-stage6/available/userdemo.conf"),
    overlay="stage6-overlay",  # the accounts root and alice, with public passwords
    fifos=("home/alice/userdemo.fifo",),
    modes={"bin/passwd": 0o4755, "home/alice": 0o700, "home/alice/userdemo.fifo": 0o600})
DISK = Image(
    init="stage10-firstboot",  # replaced by slopinit when the accounts are made
    programs="slopinit " + BASE_PROGRAMS + " slopnet slopfetch spam",
    units=("services-stage6/available/logger.conf", "services-stage6/available/getty.conf"),
    text=ROOT_ACCOUNT,
    modes={"bin/passwd": 0o4755})
LIVE = Image(
    init="slopinit",
    # `slopgfx login` starts login-verify (D-239).
    programs=BASE_PROGRAMS + " slopnet slopfetch spam slopgfx login-verify",
    units=("services-vga/available/logger.conf", "services-vga/available/shell.conf",
           "live/welcome.conf"),
    files={"etc/motd": "live/motd", "bin/live-session": "live/live-session",
           "bin/load-gpu-modules": "gfx/bin/load-gpu-modules"},
    text=ROOT_ACCOUNT | {
        UNITS + "/available/shell.conf": "\nafter = welcome\narg = /bin/live-session\n"},
    modes={"bin/live-session": 0o644},  # slopsh reads it
    kernel_modules=True)


# {program: its place in its package}, for example passwd: libexec/passwd (D-243).
PLACES = {Path(place).name: place for package in base_packages.PACKAGES.values()
          for place in package["programs"]}


def program(name, binaries, installed):
    """Where a program is: in a bin directory, or in the tree of an installed SPAM profile."""
    return binaries / (PLACES[name] if installed else name)


def configuration(image):
    """{path: its source} of an image's files that come from config/slop."""
    conf = ROOT / "config/slop"
    files = {"etc/slop/sloplog.conf": conf / "sloplog.conf"}
    files |= {f"{UNITS}/available/{Path(unit).name}": conf / unit for unit in image.units}
    if image.overlay:
        overlay = conf / image.overlay
        files |= {path.relative_to(overlay).as_posix(): path
                  for path in sorted(overlay.rglob("*")) if path.is_file()}
    return files | {path: conf / source for path, source in image.files.items()}


def prepare_tree(image, tree, binaries, *, installed=False, modules=None):
    """Replace the directory `tree` by the root tree of an image; returns its files.

    A missing program or account file is a FileNotFoundError, before the old tree is
    touched. Links, directories and FIFOs are not in the result.
    """
    files = {"init": program(image.init, binaries, installed)}
    for name in image.programs.split():
        files[f"bin/{name}"] = program(name, binaries, installed)
    for source in files.values():
        if not source.is_file():
            raise FileNotFoundError(errno.ENOENT, "missing binary", str(source))
    programs = set(files)
    files |= configuration(image)
    links = {f"bin/{name}": "slopbox" for name in SLOPBOX_LINKS}
    for name in (Path(unit).name for unit in image.units):
        links[f"{UNITS}/enabled/{name}"] = f"../available/{name}"
    if image.kernel_modules:
        files["lib/modules/load-order"] = modules / "load-order"
        for name in (modules / "load-order").read_text().splitlines():
            if not name.endswith(".ko") or name.startswith(".") or "/" in name:
                raise ValueError(f"invalid kernel module: {name!r}")
            files[f"lib/modules/{name}"] = modules / name
    files |= {path: None for path in image.text if path not in files}
    for path in ROOT_ACCOUNT:
        if path not in files:
            raise FileNotFoundError(errno.ENOENT, "missing account file", path)

    modes = MODES | image.modes
    directories = {Path(path) for path in DIRECTORIES}
    for path in (*DIRECTORIES, *files, *image.fifos):
        directories.update(Path(path).parents)  # with "." for the tree itself
    if tree.exists():
        shutil.rmtree(tree)
    for path in sorted(directories):
        (tree / path).mkdir(parents=True)
        (tree / path).chmod(modes.get(path.as_posix(), 0o755))
    placed = []
    for path, source in files.items():
        executable = path == "init" or path.startswith("bin/")
        mode = modes.get(path, 0o755 if executable else 0o644)
        content, text = source.read_bytes() if source else b"", image.text.get(path, "")
        (tree / path).write_bytes(content + text.encode())
        (tree / path).chmod(mode)
        placed.append(Placed(path, source, mode, path in programs, bool(text)))
    for path, target in links.items():
        (tree / path).symlink_to(target)
    for path in image.fifos:
        os.mkfifo(tree / path)
        (tree / path).chmod(modes[path])
    return placed


def ext4(tree, image, work, epoch="0"):
    run("env", f"SOURCE_DATE_EPOCH={epoch}", "IMAGE_SIZE=256M",
        ROOT / "scripts/make-disk-image.sh", "--tree", tree, image, work)


def report_tree(report, prefix, tree, placed):
    report.tree(prefix, tree, {file.path: file.source for file in placed},
                programs={file.path for file in placed if file.program},
                texts={file.path for file in placed if file.text})


def report_root(report, tree, placed):
    """The entries of an ext4 image made from a tree."""
    report_tree(report, "root", tree, placed)
    report.add("root/dev/console", "device", 0o600, "5:1", source="scripts/make-disk-image.sh")
    report.add("root/lost+found", "directory", 0o700, source="mke2fs")


def stage6(args):
    """BIN IMAGE TREE, or --installed SPAM STATE IMAGE TREE: the Stage 6 image from the
    programs in BIN, or from the default profile of the SPAM state directory STATE and
    nowhere else (D-237). The report of the image is IMAGE.report (D-251), and TREE, for tests, is
    what the image was made from. All three replace the previous ones as one set, or none does.
    Until then they are in a private directory, because two builds may have the same IMAGE and
    TREE."""
    installed = args[:1] == ["--installed"]
    if len(args) != (5 if installed else 3):
        sys.exit("usage: stage10.py stage6 BIN IMAGE TREE\n"
                 "       stage10.py stage6 --installed SPAM STATE IMAGE TREE")
    # Not where the last name leads to, if it is a link: that is another file.
    image, tree = (path.parent.resolve() / path.name for path in map(Path, args[-2:]))
    for path in (image, tree):
        if (ROOT / "build").resolve() not in path.parents or path.name == "..":
            sys.exit(f"stage10: the image and its tree must be under {ROOT / 'build'}: {path}")
        if path.is_symlink():
            sys.exit(f"stage10: {path} is a symbolic link; nothing was replaced")
    # Replacing the tree removes what is in it, so it must be apart from the inputs and the image.
    report = image.with_name(f"{image.name}.report")
    for path in (*(Path(name).resolve() for name in args[installed:-2]), image, report):
        if tree == path or tree in path.parents or path in tree.parents:
            sys.exit(f"stage10: {tree} is the place of the tree and overlaps {path}; "
                     "nothing was replaced")
    file_set.check(image.parent, [image.name, report.name], tree)
    binaries, profile = Path(args[0]).absolute(), None
    if installed:
        profile = Profile(args[1], args[2])
        binaries = profile.tree
    image.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=image.parent, prefix="stage6-") as directory:
        work = Path(directory)
        root, made = work / "tree/root", work / "image" / image.name
        made.parent.mkdir()
        try:
            placed = prepare_tree(STAGE6, root, binaries, installed=installed)
        except FileNotFoundError as error:
            sys.exit(f"stage10: {error.strerror}: {error.filename}")
        # After the copies, so that a program changed before it was copied is noticed. The report
        # asks SPAM for the package of each program, and that notices if this checked another
        # generation.
        if installed and subprocess.run([args[1], "check", "--root", args[2]]).returncode:
            sys.exit(f"stage10: the packages installed in {args[2]} are not intact; "
                     "no image was built")
        report = Report(binaries.parent, profile)
        report_root(report, root, placed)
        ext4(root, made, work / "ext4-work", os.environ.get("SOURCE_DATE_EPOCH") or "0")
        finish(made, image.parent, report, tree=(root, tree))


# The media. Each takes its inputs from `build` and writes its image there. The programs are
# in build/bin, or in `profile`, an installed SPAM profile (D-250), and then nowhere else.
# Its report is written beside it (D-251).

def system_tree(work, build, profile=None, *, live=False):
    tree = work / "root"
    placed = prepare_tree(LIVE if live else DISK, tree, profile.tree if profile else build / "bin",
                          installed=profile is not None, modules=build / "kmods-gpu")
    return tree, placed


def rootfs(work, build, report):
    tree, placed = system_tree(work, build, report.profile)
    report_root(report, tree, placed)
    image = work / "root.ext4"
    ext4(tree, image, work / "ext4-work")
    return image


def finish(image, build, report, *more, tree=None):
    """Move the finished image, its report and the files `more` beside it into build, and `tree`,
    a new directory, to its place: all of them or none. Only one lock for all: after it, another
    build may replace them."""
    report.write(image, image.name)
    names = image.name, f"{image.name}.report", *more
    with file_set.alone():
        file_set.publish([image.with_name(name) for name in names], build,
                         image.with_name(f"{image.name}.old"), tree)


def esp(work, kernel, loader, report, initrd=None, *, live=False):
    files = work / "fat"
    (files / "EFI/BOOT").mkdir(parents=True)
    shutil.copyfile(loader, files / "EFI/BOOT/BOOTX64.EFI")
    shutil.copyfile(kernel, files / "vmlinuz")
    title = "Slopinux Live" if live else ("Slopinux Installer" if initrd else "Slopinux")
    if initrd:
        shutil.copyfile(initrd, files / "initrd.gz")
    console = "tty0" if live else "ttyS0,115200"
    mode = "L" if live else ("1" if initrd else "0")
    entry = f"{title}\n{mode}\nconsole={console} quiet panic=1"
    if not initrd:
        entry += " root=/dev/vda2 rw rootfstype=ext4 rootwait init=/init"
    (files / "slopboot.conf").write_text(entry + "\n", encoding="ascii")
    report.tree("esp", files, {"EFI/BOOT/BOOTX64.EFI": "SlopBoot", "vmlinuz": "the kernel",
                               "initrd.gz": "initrd/"}, modes=False)
    for path in files.rglob("*"):
        os.utime(path, (FAT_EPOCH, FAT_EPOCH))
    fat = work / "esp.img"
    with fat.open("xb") as f:
        f.truncate(64 * MIB)
    run("mkfs.fat", "--invariant", "-F", "32", fat)
    run("mcopy", "-sm", "-i", fat, *sorted(files.iterdir()), "::/")
    return fat


def mbr():
    sector = bytearray(512)
    for i, (kind, start, size) in enumerate(((0xef, 1, 64), (0x83, 65, 256))):
        struct.pack_into("<B3sB3sII", sector, 446 + 16 * i, 0, b"\xfe\xff\xff",
                         kind, b"\xfe\xff\xff", start * 2048, size * 2048)
    sector[510:] = b"\x55\xaa"
    return sector


def disk(work, build, kernel, loader, profile=None):
    report = Report(build, profile)
    fat = esp(work, kernel, loader, report)
    root = rootfs(work, build, report)
    image = work / "slopinux.img"
    with image.open("xb") as out:
        out.write(mbr())
        out.seek(MIB)
        for path in (fat, root):
            with path.open("rb") as src:
                shutil.copyfileobj(src, out, MIB)
    finish(image, build, report)


def write_iso(image, tree, label, report, *boot):
    """The same bytes at any time and for any builder: fixed dates and owner."""
    run("xorriso", "-as", "mkisofs", "-V", label, *boot,
        "--modification-date=2000010100000000", "--set_all_file_dates", "2000010100000000",
        "-uid", "0", "-gid", "0", "-o", image, tree)
    catalog = image.with_name("boot.catalog")  # which xorriso adds
    run("xorriso", "-osirrox", "on", "-indev", image, "-extract", "/boot.catalog", catalog)
    report.add("iso/boot.catalog", "file", stat.S_IMODE(catalog.stat().st_mode), digest(catalog),
               source="xorriso")


# The report of the disk in the installer. slopinux.img beside it can be another disk: a later
# one, or one from a lock with other versions.
INSTALLED_REPORT = "slopinux.iso.disk.report"


def iso(work, build, kernel, loader, profile=None):
    tree = work / "installer"
    (tree / "dev").mkdir(parents=True)
    (tree / "dev").chmod(0o755)
    installer = program("stage10-install", profile.tree if profile else build / "bin",
                        profile is not None)
    copy_file(installer, tree / "init", 0o755)
    report = Report(build, profile)
    report.tree("initrd", tree, {"init": installer}, programs={"init"})
    report.add("initrd/dev/console", "device", 0o600, "5:1")
    # Read once: another build may replace both files, but not while this has the lock.
    with file_set.alone():
        installed_disk = (build / "slopinux.img").read_bytes()
        sha256 = hashlib.sha256(installed_disk).hexdigest()
        (work / INSTALLED_REPORT).write_text(renamed(
            build / "slopinux.img.report", sha256, "initrd/disk.img of slopinux.iso"))
    report.add("initrd/disk.img", "file", 0o400, sha256,
               source=f"slopinux.img, described in {INSTALLED_REPORT}")
    archive = work / "initrd"
    entries = mkcpio.collect(tree, [("dev/console", 0o600, 5, 1)], 0)
    mkcpio.add_entry(entries, "disk.img", stat.S_IFREG | 0o400, installed_disk)
    mkcpio.write_archive(entries, str(archive), 0)
    del entries, installed_disk
    initrd = work / "initrd.gz"
    with archive.open("rb") as src, gzip.GzipFile(str(initrd), "wb", mtime=0) as out:
        shutil.copyfileobj(src, out, MIB)
    cd = work / "cd"
    cd.mkdir()
    esp(work, kernel, loader, report, initrd).rename(cd / "esp.img")
    report.tree("iso", cd, {"esp.img": "esp/"})
    image = work / "slopinux.iso"
    write_iso(image, cd, "SLOPINUX", report, "-e", "esp.img", "-no-emul-boot")
    finish(image, build, report, INSTALLED_REPORT)


def live_iso(work, build, kernel, loader, profile=None):
    tree, placed = system_tree(work, build, profile, live=True)
    report = Report(build, profile)
    report_tree(report, "initrd", tree, placed)
    report.add("initrd/dev/console", "device", 0o600, "5:1")
    archive = work / "live.cpio"
    entries = mkcpio.collect(tree, [("dev/console", 0o600, 5, 1)], 0)
    mkcpio.write_archive(entries, str(archive), 0)
    initrd = work / "live.gz"
    with archive.open("rb") as src, gzip.GzipFile(str(initrd), "wb", mtime=0) as out:
        shutil.copyfileobj(src, out, MIB)
    fat = esp(work, kernel, loader, report, initrd, live=True)
    cd = work / "cd"
    cd.mkdir()
    fat.rename(cd / "esp.img")
    readme = ROOT / "config/slop/live/motd"
    copy_file(readme, cd / "README.TXT", 0o644)
    report.tree("iso", cd, {"esp.img": "esp/", "README.TXT": readme})
    image = work / "slopinux-live.iso"
    # One ESP, addressed by the optical boot catalog and by GPT on USB.
    write_iso(image, cd, "SLOPLIVE", report, "-efi-boot-part", "--efi-boot-image", "-e",
              "esp.img", "-no-emul-boot")
    finish(image, build, report)


if __name__ == "__main__":
    os.umask(0o022)
    file_set.end_on_signals()
    if sys.argv[1:2] == ["stage6"]:
        os.chdir(ROOT)
        stage6(sys.argv[2:])
        sys.exit()
    build = Path(sys.argv[1]).resolve()
    build.relative_to(ROOT / "build")
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        {"image": disk, "iso": iso, "live": live_iso}[sys.argv[4]](
            Path(tmp), build, *sys.argv[2:4])
