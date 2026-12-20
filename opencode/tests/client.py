"""Host-safe CLI errors and serial framing checks without a UART or upstream CLI."""
from pathlib import Path
import socket
import subprocess
import sys
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import demo

binary = sys.argv.pop(1)


class Client(unittest.TestCase):
    def test_usage(self):
        result = subprocess.run([binary, "--help"], capture_output=True, check=True)
        self.assertIn(b"host", result.stdout)
        for args, data in [([], b""), (["run", ""], b""), (["run", "x"*4097], b""),
                           (["run", "--stdin", "ab"], b"x"*4094),
                           (["run", "--stdin", "ab"], b"foo\0bar")]:
            result = subprocess.run([binary, *args], input=data, capture_output=True)
            self.assertEqual(result.returncode, 2)

    def test_frames(self):
        host, guest = socket.socketpair()
        with guest, patch.object(demo, "invoke", return_value=(7, b"fail")) as invoke:
            worker = threading.Thread(target=demo.bridge, args=(host, ".", {}, None), daemon=True)
            worker.start()
            guest.settimeout(3)
            guest.sendall(b"\x00\x01\xff\x00\x02hi\x10\x01")
            self.assertEqual(guest.recv(18, socket.MSG_WAITALL), b"\x02\x00\x0fInvalid prompt\n")
            self.assertEqual(guest.recv(7, socket.MSG_WAITALL), b"\x07\x00\x04fail")
            self.assertEqual(guest.recv(1), b"")
            invoke.assert_called_once_with(".", "hi", {}, None)


unittest.main()
