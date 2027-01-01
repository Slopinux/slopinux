"""Rootless builder of the Stage 6 image and the x86-64 UEFI media. Never open a host disk
as output."""
import errno
import gzip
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


def run(*args, epoch=0):
    subprocess.run(args, check=True, env=dict(os.environ, TZ="UTC", SOURCE_DATE_EPOCH=str(epoch)))


def copy_file(source, destination, mode):
    shutil.copyfile(source, destination)
    destination.chmod(mode)


# ---------------------------------------------------------------------------
# The root trees of the Stage 6 image, the disk, Live (D-247), and the installer and the disk that
# it installs (D-284). Paths are those in the image; sources are below config/slop.

class Image(NamedTuple):
    """What one image has that another has not."""
    init: str        # the program that is /init, or that the script FIRST_BOOT starts
    programs: str    # in /bin
    units: tuple     # copied to services/available and enabled
    overlay: str = ""  # a directory whose files are copied to the same paths
    files: dict = {}   # path: source
    text: dict = {}    # path: text after the file's own, or alone if it has none
    fifos: tuple = ()
    modes: dict = {}   # path: mode, where it is not that of MODES or the default
    kernel_modules: bool = False
    linked: bool = False  # the programs are links into the SPAM profile that the system will have
    scripts: str = ""     # more of /bin, slopsh scripts from packages


class Placed(NamedTuple):
    """A regular file of a tree. Its bytes are those of the source plus Image.text. Or a link to
    a program that will be in a package's place, with the program as its source."""
    path: str
    source: Path | None
    mode: int
    program: bool
    text: bool  # there is some in Image.text


UNITS = "etc/slop/services"
BASE_PROGRAMS = "slopctl sloplogd sloplog slopbox slopsh getty login passwd slopuser"
SLOPBOX_LINKS = """
    base64 cat chmod chown clear cp cut date df dmesg echo env find grep head hexdump id kill ln ls
    mkdir mount mv printf ps pwd readlink rm rmdir seq sleep sort stat strings sync tail tee touch
    umount uname uniq wc whoami xxd""".split()
# What BASE_COMMANDS in release.py, a part of the SDK, has already, but no image yet, because the program's
# release is still to come (D-288). Nothing now.
COMING_COMMANDS = set()
SECOND_NAMES = {"slopui": "slopgfx"}  # commands that are a link to a program, in the images that have it
DIRECTORIES = ("bin", "dev", "proc", "sys", "run", "tmp", "home", "root", "var/log/slop",
               "var/lib/slop", UNITS + "/available", UNITS + "/enabled")
# Directories and programs are 0755 and other files 0644, except:
# In an image that has this script /init leads to it, through a link: slopinstall takes nothing else there.
FIRST_BOOT, FIRST_BOOT_LINK = "etc/slop/first-boot.sl", "etc/slop/first-boot"
MODES = {FIRST_BOOT: 0o755, "root": 0o700, "tmp": 0o1777, "var/log/slop": 0o700, "var/lib/slop": 0o700,
         "etc/shadow": 0o600}
ROOT_ACCOUNT = {"etc/passwd": "root:x:0:0:root:/root:/bin/slopsh\n",
                "etc/group": "root:x:0:\n",
                "etc/shadow": "root:!:19000:0:99999:7:::\n"}

COMMON = {"etc/hosts": "installed/hosts", "etc/slop/terminals": "installed/terminals"}  # of the disk and of Live (D-292)

STAGE6 = Image(
    init="slopinit",
    programs=BASE_PROGRAMS + " test-journal-record test-crash-writer",  # two test programs
    units=("services-stage6/available/logger.conf", "services-stage6/available/getty.conf",
           "services-stage6/available/userdemo.conf"),
    overlay="stage6-overlay",  # the accounts root and alice, with public passwords
    fifos=("home/alice/userdemo.fifo",),
    modes={"bin/passwd": 0o4755, "home/alice": 0o700, "home/alice/userdemo.fifo": 0o600})
DISK = Image(
    init="slopsetup",  # it puts slopinit in the place of /init when the accounts are made
    # `slopgfx login`, from a package that is installed later, starts login-verify (D-239).
    programs="slopinit " + BASE_PROGRAMS + " slopnet spam login-verify",
    units=("services-stage6/available/logger.conf", "services-vga-login/available/getty-vga.conf",
           "installed/getty-serial.conf", "installed/terminals.conf"),
    files={FIRST_BOOT: "installed/first-boot", "etc/slop/serial-login": "installed/serial-login"} | COMMON,
    text=ROOT_ACCOUNT,
    modes={"bin/passwd": 0o4755})
LIVE = Image(
    init="slopinit",
    # `slopgfx login` starts login-verify (D-239).
    programs=BASE_PROGRAMS + " slopnet spam slopgfx login-verify",
    units=("services-vga/available/logger.conf", "services-vga/available/shell.conf",
           "live/welcome.conf", "installed/terminals.conf"),
    files={"etc/motd": "live/motd", "bin/live-session": "live/live-session",
           "bin/load-gpu-modules": "gfx/bin/load-gpu-modules"} | COMMON,
    text=ROOT_ACCOUNT | {
        UNITS + "/available/shell.conf": "\nafter = welcome terminals\narg = /bin/live-session\n"},
    modes={"bin/live-session": 0o644},  # slopsh reads it
    kernel_modules=True)
# What `spam bootstrap` does not install (D-284): the accounts, the services with their scripts, and links to
# programs that come from the packages.
INSTALLED = DISK._replace(
    linked=True,
    units=DISK.units + ("installed/passwd.conf", "installed/network.conf", "installed/core-repository.conf"),
    files=DISK.files | {
        "etc/slop/slopnet/eth0.conf": "installed/eth0.conf",
        "etc/spam/channels.toml": "installed/channels.toml",
    } | {
        f"etc/slop/{name}": f"installed/{name}"
        for name in ("renew-passwd", "network", "add-core", "core-repository", "gts-root-r4.pem")},
    text=ROOT_ACCOUNT | {f"{UNITS}/available/getty-{name}.conf": "\nafter = logger passwd terminals\n"
                         for name in ("vga", "serial")},
    modes={})
INSTALLER = Image(
    init="slopinit",
    programs="slopbox slopctl slopdisk slopnet slopsh spam",
    scripts="slopinstall",
    units=("medium/install-screen.conf", "medium/install-serial.conf", "medium/network.conf"),
    files={
        "etc/hosts": "installed/hosts",
        "etc/slop/install": "medium/install",
        "etc/slop/network": "installed/network",
        "etc/slop/slopnet/eth0.conf": "installed/eth0.conf",
        "etc/slop/gts-root-r4.pem": "installed/gts-root-r4.pem",
        "etc/spam/channels.toml": "installed/channels.toml",
    },
    text=ROOT_ACCOUNT)


# {program: its place in its package}, for example passwd: libexec/passwd (D-243).
PLACES = {Path(place).name: place for package in base_packages.EVERY.values()
          for place in package["programs"]}
PROFILE = "/var/lib/spam/profiles/default/current/tree"  # of the running system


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
    touched. Links, directories and FIFOs are not in the result, but the links to the
    programs of image.linked are, with the program in `binaries` as their source.
    """
    init = f"libexec/{image.init}" if FIRST_BOOT in image.files else "init"
    names = {init: image.init} | {f"bin/{name}": name for name in image.programs.split()}
    files = {path: program(name, binaries, installed) for path, name in names.items()}
    programs, linked = set(files), {}
    links = {f"bin/{name}": "slopbox" for name in SLOPBOX_LINKS}
    links |= {f"bin/{name}": program for name, program in SECOND_NAMES.items() if program in image.programs.split()}
    if init != "init":
        links |= {"init": f"/{FIRST_BOOT_LINK}", FIRST_BOOT_LINK: Path(FIRST_BOOT).name}
    if image.linked:
        files, linked = {}, files
        links |= {path: f"{PROFILE}/{PLACES[name]}" for path, name in names.items()}
    for name in image.scripts.split():
        files[f"bin/{name}"] = program(name, binaries, installed)
    for path, source in (files | linked).items():
        if not source.is_file():
            raise FileNotFoundError(errno.ENOENT, "missing binary", str(source))
        if path not in programs and not source.read_bytes().startswith(b"#!/bin/slopsh\n"):
            raise ValueError(f"not a slopsh script: {source}")
    for source in linked.values():
        # The copies get their mode below, but here the file in the package is what will be run.
        if (mode := stat.S_IMODE(source.stat().st_mode)) != 0o755:
            raise ValueError(f"a program with the mode {mode:04o} instead of 0755: {source}")
    files |= configuration(image)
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
    for path in (*DIRECTORIES, *files, *links, *image.fifos):
        directories.update(Path(path).parents)  # with "." for the tree itself
    if tree.exists():
        shutil.rmtree(tree)
    for path in sorted(directories):
        (tree / path).mkdir(parents=True)
        (tree / path).chmod(modes.get(path.as_posix(), 0o755))
    placed = []
    for path, source in files.items():
        executable = path == "init" or path.startswith(("bin/", "libexec/"))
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
    return placed + [Placed(path, source, 0o777, True, False) for path, source in linked.items()]


def ext4(tree, image, work, epoch="0", size=256):
    run("env", f"SOURCE_DATE_EPOCH={epoch}", f"IMAGE_SIZE={size}M",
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

def system_tree(image, work, build, profile=None):
    tree = work / "root"
    placed = prepare_tree(image, tree, profile.tree if profile else build / "bin",
                          installed=profile is not None, modules=build / "kmods-gpu")
    return tree, placed


def rootfs(root, size, work, build, report):
    tree, placed = system_tree(root, work, build, report.profile)
    report_root(report, tree, placed)
    image = work / "root.ext4"
    ext4(tree, image, work / "ext4-work", size=size)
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


# What the kernel's licence asks for beside it (D-289). kernel-pin.py unpacks the kernel's release, so
# these are in one directory with a pinned kernel, and another one, for a test, has none of them.
NOTICES = ("COPYING", "GPL-2.0", "kernel.lock", "pinned")
SOURCE = """The file vmlinuz is the Linux kernel. It is free software under the GNU General Public License,
version 2: see COPYING and GPL-2.0 beside this file. The programs of Slopinux are not part of it.

Its complete source, the configuration and the scripts that built it are at
{page}

The source there is the file
{url}
with the SHA-256
{digest}
"""


def notices(kernel):
    """{file name: bytes} for licenses/linux on the boot partition."""
    copying, gpl, source, pinned = (kernel.with_name(name) for name in NOTICES)
    if not all(path.is_file() for path in (copying, gpl, source, pinned)):
        return {}
    digest, url = source.read_text().split()
    archive = pinned.read_text().split()[1]  # .../releases/download/TAG/FILE
    page = archive.rpartition("/")[0].replace("/releases/download/", "/releases/tag/")
    return {"COPYING": copying.read_bytes(), "GPL-2.0": gpl.read_bytes(),
            "SOURCE.txt": SOURCE.format(page=page, url=url, digest=digest).encode()}


def licences():
    """{place in licenses/ on the boot partition: its source} of everything but the kernel (D-294)."""
    texts = ROOT / "config/slop/licenses"
    return {"slopinux/LICENSE": ROOT / "LICENSE"} | {
        path.relative_to(texts).as_posix(): path for path in sorted(texts.rglob("*")) if path.is_file()}


# What the kernel leaves to a distribution (D-292). As parameters they count before /init starts: nobody can make a
# link to a file that is not theirs or be led through one in a shared directory, only root sees the kernel's
# addresses, and everybody may ping.
SETTINGS = ("sysctl.fs.protected_hardlinks=1 sysctl.fs.protected_symlinks=1 sysctl.kernel.kptr_restrict=1 "
            'sysctl.net.ipv4.ping_group_range="0 2147483647"')
# In the partition table, so that the kernel finds the disk under any name (D-292). It is the same on every disk.
DISK_ID = 0x51090151


def no_boot_program(fat):
    """Remove what mkfs.fat puts into the boot sector and its copy: a small program for computers without UEFI. It
    says that the disk is not bootable. Nothing starts it, and it is under the licence of mkfs.fat (D-294)."""
    with fat.open("r+b") as image:
        image.seek(50)  # BPB_BkBootSec
        copy = int.from_bytes(image.read(2), "little")
        for sector in (0, copy):
            image.seek(sector * 512 + 90)  # after BS_FilSysType, before the signature
            image.write(bytes(420))


def esp(work, kernel, loader, report, initrd=None, *, live=False, startable=True):
    """startable: else the loader has another name, and slopinstall gives it the right one as its last step."""
    kernel = Path(kernel)
    files = work / "fat"
    (files / "EFI/BOOT").mkdir(parents=True)
    loader_name = "BOOTX64.EFI" if startable else "BOOTX64.NEW"
    shutil.copyfile(loader, files / "EFI/BOOT" / loader_name)
    shutil.copyfile(kernel, files / "vmlinuz")
    title = "Slopinux Live" if live else ("Slopinux Installer" if initrd else "Slopinux")
    if initrd:
        shutil.copyfile(initrd, files / "initrd.gz")
    # The kernel writes to both. The last is /dev/console, where slopinit writes.
    console = "tty0" if live else "ttyS0,115200 console=tty0"
    mode = "L" if live else ("1" if initrd else "0")
    entry = f"{title}\n{mode}\n{SETTINGS} console={console} quiet panic=1"
    if not initrd:
        entry += f" root=PARTUUID={DISK_ID:08x}-02 rw rootfstype=ext4 rootwait init=/init"
    (files / "slopboot.conf").write_text(entry + "\n", encoding="ascii")
    texts = {f"licenses/linux/{name}": content for name, content in notices(kernel).items()}
    ours = {f"licenses/{name}": source for name, source in licences().items()}
    for name, content in (texts | {name: source.read_bytes() for name, source in ours.items()}).items():
        (files / name).parent.mkdir(parents=True, exist_ok=True)
        (files / name).write_bytes(content)
    report.tree("esp", files, dict.fromkeys(texts, "the kernel's release") | ours | {
        f"EFI/BOOT/{loader_name}": "SlopBoot", "vmlinuz": "the kernel", "initrd.gz": "initrd/"},
        modes=False)
    for path in files.rglob("*"):
        os.utime(path, (FAT_EPOCH, FAT_EPOCH))
    fat = work / "esp.img"
    with fat.open("xb") as f:
        f.truncate(64 * MIB)
    run("mkfs.fat", "--invariant", "-F", "32", fat)
    no_boot_program(fat)
    # One by one, because `mcopy -s` takes the order in which this computer's file system lists a folder.
    for path in sorted(files.rglob("*")):
        name = "::/" + path.relative_to(files).as_posix()
        if path.is_dir():
            run("mmd", "-i", fat, name, epoch=FAT_EPOCH)
        else:
            run("mcopy", "-m", "-i", fat, path, name)
    return fat


def mbr(root_size):
    sector = bytearray(512)
    struct.pack_into("<I", sector, 440, DISK_ID)
    for i, (kind, start, size) in enumerate(((0xef, 1, 64), (0x83, 65, root_size))):
        struct.pack_into("<B3sB3sII", sector, 446 + 16 * i, 0, b"\xfe\xff\xff",
                         kind, b"\xfe\xff\xff", start * 2048, size * 2048)
    sector[510:] = b"\x55\xaa"
    return sector


def disk(work, build, kernel, loader, profile=None, *, name="slopinux.img", root=DISK, size=256):
    """size: of the root filesystem, in MiB."""
    report = Report(build, profile)
    fat = esp(work, kernel, loader, report, startable=name != TEMPLATE)
    root = rootfs(root, size, work, build, report)
    image = work / name
    with image.open("xb") as out:
        out.write(mbr(size))
        out.seek(MIB)
        for path in (fat, root):
            with path.open("rb") as src:
                shutil.copyfileobj(src, out, MIB)
    finish(image, build, report)


# One ESP, addressed by the optical boot catalog and by GPT on USB.
BOOT = "-efi-boot-part", "--efi-boot-image", "-e", "esp.img", "-no-emul-boot"


def write_iso(image, tree, label, report):
    """The same bytes at any time and for any builder: fixed dates and owner."""
    run("xorriso", "-as", "mkisofs", "-V", label, *BOOT,
        "--modification-date=2000010100000000", "--set_all_file_dates", "2000010100000000",
        "-uid", "0", "-gid", "0", "-o", image, tree)
    catalog = image.with_name("boot.catalog")  # which xorriso adds
    run("xorriso", "-osirrox", "on", "-indev", image, "-extract", "/boot.catalog", catalog)
    report.add("iso/boot.catalog", "file", stat.S_IMODE(catalog.stat().st_mode), digest(catalog),
               source="xorriso")


INSTALLED_REPORT = "slopinux.iso.disk.report"  # of the template of the disk in the installer
TEMPLATE = "template.img"
LINKS = "media/links"  # of the template, one "PATH TARGET" on each line


def template(work, build, kernel, loader, profile):
    """The start of an installed disk, for slopdisk. The kernel makes the ext4 larger there."""
    disk(work, build, kernel, loader, profile, name=TEMPLATE, root=INSTALLED, size=64)
    # slopinstall compares every link with this list when it reads the new disk back.
    tree = work / "root"
    (build / LINKS).write_text("".join(
        f"/{path.relative_to(tree).as_posix()} {path.readlink()}\n"
        for path in sorted(tree.rglob("*")) if path.is_symlink()))


def iso(work, build, kernel, loader, profile):
    """The installer (D-284). locked_image.py puts the signed packages and their lock
    into build/media, template() the list of its links, and the template is beside it."""
    tree, placed = system_tree(INSTALLER, work, build, profile)
    (tree / "mnt").mkdir()
    shutil.copytree(build / "media", tree / "media")
    shutil.copyfile(build / TEMPLATE, tree / "media/disk.img")
    for path in (tree / "media", *(tree / "media").rglob("*")):
        path.chmod(0o755 if path.is_dir() else 0o444)
    report = Report(build, profile)
    sources = {f"media/{path.relative_to(build / 'media').as_posix()}": "the SPAM repository"
               for path in (build / "media").rglob("*")}
    sources["media/disk.img"] = f"{TEMPLATE}, described in {INSTALLED_REPORT}"
    sources[LINKS] = f"the links of {TEMPLATE}"
    report.tree("initrd", tree, sources | {file.path: file.source for file in placed},
                programs={file.path for file in placed if file.program},
                texts={file.path for file in placed if file.text})
    (work / INSTALLED_REPORT).write_text(renamed(
        build / f"{TEMPLATE}.report", digest(build / TEMPLATE),
        "initrd/media/disk.img of slopinux.iso"))
    initrd = packed(work, tree, report)
    cd = work / "cd"
    cd.mkdir()
    esp(work, kernel, loader, report, initrd).rename(cd / "esp.img")
    report.tree("iso", cd, {"esp.img": "esp/"})
    image = work / "slopinux.iso"
    write_iso(image, cd, "SLOPINUX", report)
    finish(image, build, report, INSTALLED_REPORT)


def packed(work, tree, report):
    """The tree as a compressed initramfs."""
    report.add("initrd/dev/console", "device", 0o600, "5:1")
    archive, initrd = work / "initrd", work / "initrd.gz"
    mkcpio.write_archive(mkcpio.collect(tree, [("dev/console", 0o600, 5, 1)], 0), str(archive), 0)
    with archive.open("rb") as src, gzip.GzipFile(str(initrd), "wb", mtime=0) as out:
        shutil.copyfileobj(src, out, MIB)
    return initrd


def live_iso(work, build, kernel, loader, profile=None):
    tree, placed = system_tree(LIVE, work, build, profile)
    report = Report(build, profile)
    report_tree(report, "initrd", tree, placed)
    fat = esp(work, kernel, loader, report, packed(work, tree, report), live=True)
    cd = work / "cd"
    cd.mkdir()
    fat.rename(cd / "esp.img")
    readme = ROOT / "config/slop/live/motd"
    copy_file(readme, cd / "README.TXT", 0o644)
    report.tree("iso", cd, {"esp.img": "esp/", "README.TXT": readme})
    image = work / "slopinux-live.iso"
    write_iso(image, cd, "SLOPLIVE", report)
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
        {"image": disk, "live": live_iso}[sys.argv[4]](
            Path(tmp), build, *sys.argv[2:4])
