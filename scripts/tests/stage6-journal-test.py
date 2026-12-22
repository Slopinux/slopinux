"""Replay a delayed logger and a failed send on the crash test's console."""
import runpy
import time
import unittest
from pathlib import Path

from stage6_journal import read_record, send_record

crash = runpy.run_path(str(Path(__file__).with_name("stage6-crash-test.py")))
Console = crash["Console"]


class Replay(Console):
    def __init__(self, replies):
        super().__init__(None, time.monotonic() + 5)
        self.replies = iter(replies)

    def type(self, command):
        self.output += command.rstrip() + b"\r\n"
        reply = next(self.replies, None)
        if reply is not None:
            self.output += reply + b"slopsh$ "

    def read(self, seconds):
        return False


class JournalTest(unittest.TestCase):
    def test_slow_root_write(self):
        class SlowProbe(Replay):
            def wait_for(self, needle, seconds=30):
                return seconds >= 20 and super().wait_for(needle, seconds)

        c = SlowProbe([b"rw-1\r\n"])
        self.assertTrue(crash["probe_root"](c, 1))

    def test_ingest_pending(self):
        # A successful socket write can precede the first matching query.
        c = Replay([b"", b"2026-12-20 21:47:19 unit[78]: marker\r\n"])
        self.assertTrue(read_record(c, b"unit", b"marker"))
        self.assertTrue(c.wait_for(b"slopsh$ "))
        self.assertEqual(c.output.count(b"/bin/sloplog "), 2)

    def test_query_error(self):
        c = Replay([b"sloplog: connection failed\r\n"])
        self.assertFalse(read_record(c, b"unit", b"marker"))
        self.assertEqual(c.output.count(b"/bin/sloplog "), 1)

    def test_delayed(self):
        c = Replay([b"stage6-journal-record: connect: No such file or directory\r\n",
                    b"stage6-journal-record: connect: Connection refused\r\n",
                    b"recorded unit: marker\r\n", b"2026-12-20 21:47:19 unit[78]: marker\r\n"])
        self.assertTrue(send_record(c, b"unit", b"marker"))
        self.assertTrue(read_record(c, b"unit", b"marker"))

    def test_no_echo_match(self):
        c = Replay([b"stage6-journal-record: write: Broken pipe\r\n", b""])
        c.output = b"slopsh$ "
        self.assertFalse(send_record(c, b"unit", b"marker"))
        self.assertFalse(read_record(c, b"unit", b"marker"))

    def test_history_suggestion_during_query(self):
        # Slopsh redraws the previous command while typing /bin/sloplog.
        c = Replay([b"\x1b[2mbin/stage6-journal-record unit marker\x1b[0m\r\n"])
        self.assertFalse(read_record(c, b"unit", b"marker"))

    def test_wrong_service(self):
        c = Replay([b"2026-12-20 21:47:19 other[78]: marker\r\n"])
        self.assertFalse(read_record(c, b"unit", b"marker"))


if __name__ == "__main__":
    unittest.main()
