"""Verify the disk contract shared by firmware, Linux and the installer."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import stage10


class Layout(unittest.TestCase):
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
