"""Rootless x86-64 UEFI media builder. Never open a host disk as output."""
import gzip
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import stat

import mkcpio

ROOT = Path(__file__).resolve().parents[1]
MIB = 1024 * 1024
FAT_EPOCH = 315532800  # 1980-01-01 UTC


def run(*args):
    subprocess.run(args, check=True, env=dict(os.environ, TZ="UTC", SOURCE_DATE_EPOCH="0"))


def copy_file(source, destination, mode):
    shutil.copyfile(source, destination)
    destination.chmod(mode)


def system_tree(work, binaries, *, live=False):
    tree = work / "root"
    for path in ("bin", "dev", "proc", "sys", "run", "tmp", "home", "root",
                 "etc/slop/services/available", "etc/slop/services/enabled",
                 "var/log/slop", "var/lib/slop"):
        (tree / path).mkdir(parents=True, exist_ok=True)
    # Only directories exist at this point, including implicit parents.
    for directory in [tree, *tree.rglob("*")]:
        directory.chmod(0o755)
    for path in ("root", "var/log/slop", "var/lib/slop"):
        (tree / path).chmod(0o700)
    (tree / "tmp").chmod(0o1777)
    for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                 "passwd slopuser slopnet slopfetch spam").split():
        copy_file(binaries / name, tree / "bin" / name, 0o755)
    if live:
        (tree / "bin/slopinit").rename(tree / "init")
        # `slopgfx login` starts login-verify (D-239).
        for name in ("slopgfx", "login-verify"):
            copy_file(binaries / name, tree / "bin" / name, 0o755)
    else:
        copy_file(binaries / "stage10-firstboot", tree / "init", 0o755)
    for cmd in ("base64 cat chmod chown cp cut date df dmesg echo env find grep head hexdump "
                "id kill ln ls mkdir mount mv printf ps pwd readlink rm rmdir seq sleep sort "
                "stat strings tail tee touch umount uname uniq wc whoami xxd").split():
        (tree / "bin" / cmd).symlink_to("slopbox")
    conf = ROOT / "config/slop"
    copy_file(conf / "sloplog.conf", tree / "etc/slop/sloplog.conf", 0o644)
    services = tree / "etc/slop/services"
    units = conf / ("services-vga" if live else "services-stage6")
    for unit in ("logger.conf", "shell.conf" if live else "getty.conf"):
        copy_file(units / "available" / unit, services / "available" / unit, 0o644)
        (services / "enabled" / unit).symlink_to("../available/" + unit)
    if live:
        copy_file(conf / "live/welcome.conf", services / "available/welcome.conf", 0o644)
        (services / "enabled/welcome.conf").symlink_to("../available/welcome.conf")
        with (services / "available/shell.conf").open("a") as f:
            f.write("\nafter = welcome\narg = /bin/live-session\n")
        copy_file(conf / "live/motd", tree / "etc/motd", 0o644)
        copy_file(conf / "live/live-session", tree / "bin/live-session", 0o644)
        copy_file(conf / "gfx/bin/load-gpu-modules", tree / "bin/load-gpu-modules", 0o755)
        modules = binaries.parent / "kmods-gpu"
        target = tree / "lib/modules"
        target.mkdir(parents=True)
        target.parent.chmod(0o755)
        target.chmod(0o755)
        copy_file(modules / "load-order", target / "load-order", 0o644)
        for name in (target / "load-order").read_text().splitlines():
            if not name.endswith(".ko") or name.startswith(".") or "/" in name:
                raise ValueError(f"invalid kernel module: {name!r}")
            copy_file(modules / name, target / name, 0o644)
    (tree / "etc/passwd").write_text("root:x:0:0:root:/root:/bin/slopsh\n")
    (tree / "etc/group").write_text("root:x:0:\n")
    (tree / "etc/passwd").chmod(0o644)
    (tree / "etc/group").chmod(0o644)
    (tree / "etc/shadow").write_text("root:!:19000:0:99999:7:::\n")
    (tree / "etc/shadow").chmod(0o600)
    return tree


def rootfs(work, binaries):
    tree = system_tree(work, binaries)
    image = work / "root.ext4"
    run("env", "IMAGE_SIZE=256M", "scripts/make-disk-image.sh", "--tree",
        tree, image, work / "ext4-work")
    return image


def esp(work, kernel, loader, initrd=None, *, live=False):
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


def disk(work, build, kernel, loader):
    fat = esp(work, kernel, loader)
    root = rootfs(work, build / "bin")
    image = work / "slopinux.img"
    with image.open("xb") as out:
        out.write(mbr())
        out.seek(MIB)
        for path in (fat, root):
            with path.open("rb") as src:
                shutil.copyfileobj(src, out, MIB)
    image.replace(build / image.name)


def iso(work, build, kernel, loader):
    tree = work / "installer"
    (tree / "dev").mkdir(parents=True)
    (tree / "dev").chmod(0o755)
    copy_file(build / "bin/stage10-install", tree / "init", 0o755)
    archive = work / "initrd"
    entries = mkcpio.collect(tree, [("dev/console", 0o600, 5, 1)], 0)
    mkcpio.add_entry(entries, "disk.img", stat.S_IFREG | 0o400,
                     (build / "slopinux.img").read_bytes())
    mkcpio.write_archive(entries, str(archive), 0)
    del entries
    initrd = work / "initrd.gz"
    with archive.open("rb") as src, gzip.GzipFile(str(initrd), "wb", mtime=0) as out:
        shutil.copyfileobj(src, out, MIB)
    cd = work / "cd"
    cd.mkdir()
    esp(work, kernel, loader, initrd).rename(cd / "esp.img")
    image = work / "slopinux.iso"
    run("xorriso", "-as", "mkisofs", "-V", "SLOPINUX", "-e", "esp.img",
        "-no-emul-boot", "--modification-date=2000010100000000",
        "--set_all_file_dates", "2000010100000000", "-o", image, cd)
    image.replace(build / image.name)


def live_iso(work, build, kernel, loader):
    tree = system_tree(work, build / "bin", live=True)
    archive = work / "live.cpio"
    entries = mkcpio.collect(tree, [("dev/console", 0o600, 5, 1)], 0)
    mkcpio.write_archive(entries, str(archive), 0)
    initrd = work / "live.gz"
    with archive.open("rb") as src, gzip.GzipFile(str(initrd), "wb", mtime=0) as out:
        shutil.copyfileobj(src, out, MIB)
    fat = esp(work, kernel, loader, initrd, live=True)
    cd = work / "cd"
    cd.mkdir()
    fat.rename(cd / "esp.img")
    copy_file(ROOT / "config/slop/live/motd", cd / "README.TXT", 0o644)
    image = work / "slopinux-live.iso"
    # One ESP, addressed by the optical boot catalog and by GPT on USB.
    run("xorriso", "-as", "mkisofs", "-V", "SLOPLIVE", "-efi-boot-part",
        "--efi-boot-image", "-e", "esp.img",
        "-no-emul-boot", "--modification-date=2000010100000000",
        "--set_all_file_dates", "2000010100000000", "-o", image, cd)
    image.replace(build / image.name)


if __name__ == "__main__":
    build = Path(sys.argv[1]).resolve()
    build.relative_to(ROOT / "build")
    os.umask(0o022)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        {"image": disk, "iso": iso, "live": live_iso}[sys.argv[4]](
            Path(tmp), build, *sys.argv[2:4])
