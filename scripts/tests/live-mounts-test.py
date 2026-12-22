"""Replay Live serial mount tables without booting firmware."""
from pathlib import Path
import runpy
import tempfile
import unittest

live = runpy.run_path(str(Path(__file__).with_name("live-iso-test.py")))
check_mounts = live["check_mounts"]
ROOT = b"rootfs / rootfs rw 0 0\r\n"
SYSTEM = b"devtmpfs /dev devtmpfs rw,nosuid 0 0\r\nproc /proc proc rw 0 0\r\n"


class LiveMounts(unittest.TestCase):
    def test_usb_tail_write(self):
        build = Path(__file__).resolve().parents[2] / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=build) as tmp:
            disk = Path(tmp) / "sentinel.img"
            stick = Path(tmp) / "usb.img"
            disk.write_bytes(b"unchanged")
            with stick.open("xb") as f:
                f.truncate(1024**2 + 1)
            original = {p: live["digest"](p) for p in (disk, stick)}
            live["check_unchanged"](original)
            with stick.open("r+b") as f:
                f.seek(-1, 2)
                f.write(b"x")
            with self.assertRaisesRegex(RuntimeError, "usb.img changed"):
                live["check_unchanged"](original)

    def test_ram(self):
        for fs in (b"rootfs", b"tmpfs", b"ramfs"):
            check_mounts(ROOT.replace(b"rootfs", fs) + SYSTEM)

    def test_reject(self):
        for table in (
            ROOT + SYSTEM + b"/dev/sda1 /mnt/usb vfat rw 0 0\r\n",
            ROOT + SYSTEM + b"/dev/sr0 /mnt/cd iso9660 ro 0 0\r\n",
            b"/dev/sda2 / ext4 rw 0 0\r\n" + SYSTEM,
            ROOT + b"/dev/vda /mnt ext4 rw 0 0\n",
            b"UUID=1234 / ext4 rw 0 0\n",
            SYSTEM,
            ROOT + ROOT,
            ROOT + b"truncated",
        ):
            with self.subTest(table=table), self.assertRaises(RuntimeError):
                check_mounts(table)


if __name__ == "__main__":
    unittest.main()
