"""Replay a delayed logger and a failed send on the crash test's console."""
import runpy
import time
import unittest
from pathlib import Path

from stage6_journal import read_record, send_record

Console = runpy.run_path(str(Path(__file__).with_name("stage6-crash-test.py")))["Console"]


class Replay(Console):
    def __init__(self, replies):
        super().__init__(None, time.monotonic() + 5)
        self.replies = iter(replies)

    def type(self, command):
        self.output += command.rstrip() + b"\r\n" + next(self.replies) + b"slopsh$ "

    def read(self, seconds):
        return False


class JournalTest(unittest.TestCase):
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
        # slopsh redraws the previous command while typing /bin/sloplog.
        c = Replay([b"\x1b[2mbin/stage6-journal-record unit marker\x1b[0m\r\n"])
        self.assertFalse(read_record(c, b"unit", b"marker"))

    def test_wrong_service(self):
        c = Replay([b"2026-12-20 21:47:19 other[78]: marker\r\n"])
        self.assertFalse(read_record(c, b"unit", b"marker"))


if __name__ == "__main__":
    unittest.main()
