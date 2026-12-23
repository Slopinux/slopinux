"""Verify the disk contract shared by firmware, Linux and the installer."""
import os
from pathlib import Path
import re
import stat
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import stage10


class Layout(unittest.TestCase):
    def test_live_tree(self):
        binaries = Path(sys.argv[0]).resolve().parents[2] / "build"
        with tempfile.TemporaryDirectory(dir=binaries) as tmp:
            work = Path(tmp)
            for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                         "passwd slopuser slopnet slopfetch spam slopgfx login-verify").split():
                (work / "bin").mkdir(exist_ok=True)
                (work / "bin" / name).write_text(name)
            (work / "kmods-gpu").mkdir()
            (work / "kmods-gpu/load-order").write_text("psmouse.ko\n")
            (work / "kmods-gpu/psmouse.ko").write_bytes(b"fixture")
            conf = work / "config/slop"
            units = conf / "services-vga/available"
            units.mkdir(parents=True)
            (conf / "live").mkdir()
            (conf / "gfx/bin").mkdir(parents=True)
            for name in ("sloplog.conf", "services-vga/available/logger.conf",
                         "live/live-session", "gfx/bin/load-gpu-modules",
                         "services-vga/available/shell.conf", "live/welcome.conf", "live/motd"):
                path = conf / name
                path.write_bytes((stage10.ROOT / "config/slop" / name).read_bytes())
                path.chmod(0o600)
            with patch.object(stage10, "ROOT", work):
                tree = stage10.system_tree(work, work / "bin", live=True)
            self.assertEqual((tree / "init").read_text(), "slopinit")
            enabled = tree / "etc/slop/services/enabled"
            self.assertEqual({p.name for p in enabled.iterdir()},
                             {"logger.conf", "shell.conf", "welcome.conf"})
            self.assertIn("tty = tty1", (enabled / "shell.conf").read_text())
            self.assertIn("arg = /bin/live-session", (enabled / "shell.conf").read_text())
            session = (tree / "bin/live-session").read_text()
            self.assertIn("if ! slopgfx desktop --live terminal 2>/run/live-desktop-started/error", session)
            self.assertIn("Retry: slopgfx desktop --live terminal", session)
            self.assertEqual((tree / "lib/modules/psmouse.ko").read_bytes(), b"fixture")
            for path in [tree / "bin/slopgfx", tree / "bin/login-verify",
                         tree / "bin/load-gpu-modules", tree / "lib", tree / "lib/modules"]:
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o755, path)
            for path in [tree / "etc/motd", tree / "bin/live-session",
                         *(tree / "lib/modules").iterdir(), *enabled.iterdir()]:
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o644, path)
            self.assertFalse((tree / "disk.img").exists())
            self.assertFalse(list(tree.rglob("stage10-*")))

    def test_root_tree(self):
        build = stage10.ROOT / "build"
        build.mkdir(exist_ok=True)
        script = (stage10.ROOT / "scripts/make-stage6-root-image.sh").read_text()
        commands = re.search(r'for command in ([^;]+); do\s+ln -s slopbox ',
                             script.replace("\\\n", " ")).group(1).split()
        for mask, builder in ((0o077, 0o022), (0o002, 0o022), (0o022, 0o077), (0o022, 0o002)):
            with self.subTest(source=oct(mask), builder=oct(builder)), tempfile.TemporaryDirectory(dir=build) as tmp:
                work = Path(tmp)
                previous = os.umask(mask)
                try:
                    binaries = work / "bin"
                    binaries.mkdir()
                    for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                                 "passwd slopuser slopnet slopfetch spam stage10-firstboot").split():
                        (binaries / name).touch(mode=0o777)
                    conf = work / "config/slop"
                    units = conf / "services-stage6/available"
                    units.mkdir(parents=True)
                    for path in (conf / "sloplog.conf", units / "logger.conf", units / "getty.conf"):
                        path.touch()
                    os.umask(builder)
                    with patch.object(stage10, "ROOT", work), patch.object(stage10, "run"):
                        stage10.rootfs(work, binaries)
                finally:
                    os.umask(previous)
                tree = work / "root"
                links = {p.name: os.readlink(p) for p in (tree / "bin").iterdir() if p.is_symlink()}
                self.assertEqual(links, dict.fromkeys(commands, "slopbox"))
                for path in [tree, *tree.rglob("*")]:
                    if path.is_symlink():
                        continue
                    name = path.relative_to(tree).as_posix()
                    program = name == "init" or name.startswith("bin/")
                    default = 0o755 if path.is_dir() or program else 0o644
                    mode = {"root": 0o700, "var/log/slop": 0o700, "var/lib/slop": 0o700,
                            "tmp": 0o1777, "etc/shadow": 0o600}.get(name, default)
                    self.assertEqual(stat.S_IMODE(path.stat().st_mode), mode, name)

    def test_partitions(self):
        sector = stage10.mbr()
        self.assertEqual(len(sector), 512)
        self.assertEqual(sector[510:], b"\x55\xaa")
        self.assertEqual(sector[478:510], bytes(32))
        esp = struct.unpack_from("<B3xII", sector, 450)
        root = struct.unpack_from("<B3xII", sector, 466)
        self.assertEqual(esp, (0xef, 2048, 131072))
        self.assertEqual(root, (0x83, esp[1] + esp[2], 524288))
        self.assertEqual((root[1] + root[2]) * 512, 321 * 1024**2)


unittest.main()
