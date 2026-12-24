"""A boot that hangs at power-off keeps the console output after its last expected prompt.

stage10-test.py runs here with a QEMU that prints a panic there and does not end."""
import contextlib
import io
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

QEMU = """#!/bin/sh
echo "SlopBoot  /  Slopinux Installer"
echo "Loading Linux..."
echo "Installation aborted"
sleep 0.2
echo "Kernel panic at power-off"
exec sleep 60
"""


class Hang(unittest.TestCase):
    def test_output_is_kept(self):
        build = Path(__file__).resolve().parents[2] / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=build) as tmp:
            work = Path(tmp)
            (work / "logs").mkdir()
            (work / "bin").mkdir()
            (work / "bin/qemu-system-x86_64").write_text(QEMU)
            (work / "bin/qemu-system-x86_64").chmod(0o755)
            script = str(Path(__file__).with_name("stage10-test.py"))
            printed = io.StringIO()
            with patch.dict(os.environ, PATH=f"{work}/bin:{os.environ['PATH']}", TIMEOUT="4",
                            QEMU_ACCEL="tcg"), \
                 patch.object(sys, "argv", [script, tmp, "firmware"]):
                boot = runpy.run_path(script)["boot"]
                with contextlib.redirect_stderr(printed), \
                     self.assertRaises(subprocess.TimeoutExpired):
                    boot(work / "disk", "hang", [(b"Installation aborted", None)], cd=True)
            log = (work / "logs/stage10-hang.log").read_text()
            for name, text in (("the log", log), ("the printed tail", printed.getvalue())):
                self.assertEqual(text.count("Kernel panic at power-off"), 1, name)


if __name__ == "__main__":
    unittest.main()
