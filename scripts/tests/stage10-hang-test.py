"""A boot that hangs at power-off keeps the console output after its last expected prompt.

stage10-test.py, medium-test.py and live-iso-test.py run here with a QEMU that prints a panic there and
does not end. The computer of medium-test.py must also be gone if it stops before the kernel starts."""
import contextlib
import io
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

TESTS = Path(__file__).resolve().parent
# Prints the console output it is given, then the panic. With a QMP socket it answers every
# command, and the panic comes after the one that is given too.
QEMU = r"""#!/usr/bin/env python3
import json, os, socket, sys, threading, time
lines, last = json.loads(os.environ["FAKE_CONSOLE"])
qmp = [arg for arg in sys.argv if arg.startswith("unix:")]
server = socket.socket(socket.AF_UNIX)
if qmp:
    server.bind(qmp[0].removeprefix("unix:").split(",")[0])
    server.listen()
print(*lines, sep="\n", flush=True)
panic = threading.Timer(0.5, print, ["Kernel panic at power-off"], {"flush": True})
while qmp:  # one connection after the other
    stream = server.accept()[0].makefile("rw")
    print(json.dumps({"QMP": {}}), file=stream, flush=True)
    for line in stream:
        drive = {"device": "target", "stats": {"rd_bytes": 0}}
        print(json.dumps({"return": [drive]}), file=stream, flush=True)
        if last in line and not panic.is_alive():
            panic.start()
panic.start()
time.sleep(60)
"""


class Hang(unittest.TestCase):
    def run_boot(self, script, lines, last, error, call):
        """Run call(its globals, a directory). It must fail with the error and keep the panic."""
        build = TESTS.parents[1] / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=build) as tmp:
            work = Path(tmp)
            (work / "logs").mkdir()
            (work / "bin").mkdir()
            (work / "bin/qemu-system-x86_64").write_text(QEMU)
            (work / "bin/qemu-system-x86_64").chmod(0o755)
            printed = io.StringIO()
            with patch.dict(os.environ, PATH=f"{work}/bin:{os.environ['PATH']}", TIMEOUT="4",
                            QEMU_ACCEL="tcg", FAKE_CONSOLE=json.dumps([lines, last]), BUILD=tmp), \
                 patch.object(sys, "argv", [script, tmp, "firmware"]):
                names = runpy.run_path(str(TESTS / script))
                with contextlib.redirect_stderr(printed), self.assertRaises(error) as raised:
                    call(names, work)
                if error is SystemExit:  # its text is what Python prints
                    printed.write(raised.exception.code)
            logs = list((work / "logs").glob("*.log"))
            self.assertEqual(len(logs), 1)
            for name, text in (("the log", logs[0].read_text()),
                               ("the printed tail", printed.getvalue())):
                self.assertEqual(text.count("Kernel panic at power-off"), 1, name)

    def test_disk(self):
        self.run_boot(
            "stage10-test.py",
            ["SlopBoot  /  Slopinux", "Loading Linux...", "Setup failed"], "",
            subprocess.TimeoutExpired, lambda names, work: names["boot"](
                work / "disk", "hang", [(b"Setup failed", None)]))

    def test_install(self):
        """This boot waits for a line of the guest, not for QEMU's end, and asks QEMU's monitor."""
        def boot(names, work):
            names["Console"].__init__.__globals__["OVMF"] = "firmware"
            with names["Console"]("hang", work / "disk", iso=work / "iso", monitor=True) as console:
                console.until("Verifying the disk.\n")
                self.assertEqual(console.disk_reads(), 0)
                console.until("Power down")
        self.run_boot(
            "medium-test.py",
            ["SlopBoot  /  Slopinux Installer", "Loading Linux...", "Verifying the disk."],
            "query-blockstats", SystemExit, boot)

    def stall(self, *lines):
        """The boot stops before Console has its prompts. QEMU must be gone, and the log complete."""
        def boot(names, work):
            names["Console"].__init__.__globals__["OVMF"] = "firmware"
            console = names["Console"]("hang", work / "disk", iso=work / "iso")
            program, console.args[0] = console.args[0], work / "no-qemu"
            with self.assertRaises(FileNotFoundError), console:
                pass
            self.assertTrue(console.output.closed)
            console.args[0] = program
            try:
                with console:
                    self.fail("the boot did not stop")
            finally:
                with self.assertRaises(ChildProcessError):  # else it runs, or nobody has waited for it
                    os.waitpid(console.process.pid, os.WNOHANG)
                self.assertTrue(console.process.stdout.closed)
                self.assertTrue(console.output.closed)
        self.run_boot("medium-test.py", lines, "", SystemExit, boot)

    def test_before_the_loader(self):
        self.stall("BdsDxe: loading Boot0001")

    def test_in_the_loader(self):
        self.stall("SlopBoot  /  Slopinux Installer")

    def test_live(self):
        def boot(names, work):
            scope = names["boot"].__globals__
            scope.update(vga=runpy.run_path(str(TESTS / "vga-console-test.py")), accel="tcg",
                         logs=work / "logs", iso=work / "live.iso", timeout=4, desktop=lambda *_: None)
            # No pause after each key.
            scope["vga"]["QMP"].press.__globals__["time"] = SimpleNamespace(
                sleep=lambda seconds: None, monotonic=time.monotonic)
            (work / "sentinel.img").write_bytes(b"")
            names["boot"](work, "cd")
        self.run_boot(
            "live-iso-test.py",
            ["SlopBoot  /  Slopinux Live", "Starting automatically", "Loading Linux...",
             "Slopinux Live", "65534", "1", "console=tty0 quiet panic=1 slop.live=text", "livebegin",
             "none / rootfs rw 0 0", "liveend"], '"data": "w"',  # only in slopctl poweroff
            subprocess.TimeoutExpired, boot)


if __name__ == "__main__":
    unittest.main()
