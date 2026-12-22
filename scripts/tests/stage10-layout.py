"""Verify the disk contract shared by firmware, Linux and the installer."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import stage10


class Layout(unittest.TestCase):
    def test_live_tree(self):
        binaries = Path(sys.argv[0]).resolve().parents[2] / "build"
        with tempfile.TemporaryDirectory(dir=binaries) as tmp:
            work = Path(tmp)
            for name in ("slopinit slopctl sloplogd sloplog slopbox slopsh getty login "
                         "passwd slopuser slopnet slopfetch spam slopgfx").split():
                (work / "bin").mkdir(exist_ok=True)
                (work / "bin" / name).write_text(name)
            (work / "kmods-gpu").mkdir()
            (work / "kmods-gpu/load-order").write_text("psmouse.ko\n")
            (work / "kmods-gpu/psmouse.ko").write_bytes(b"fixture")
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
            self.assertFalse((tree / "disk.img").exists())
            self.assertFalse(list(tree.rglob("stage10-*")))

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
