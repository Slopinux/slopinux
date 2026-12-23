"""Run the slopgfx program itself on the host: what it refuses, and its windows.

Usage: program.py SLOPGFX OTHER

The other host tests link slopgfx's functions into test programs. This one needs no display
either, and never opens one that the host has: a limit of three open files stops every
device. The windows are clients of the desktop with two inherited descriptors (channel.h,
client.c), and here this test is the desktop. OTHER is a second build of slopgfx, by another
compiler or with other flags: both must draw the same pixels.
"""
import fcntl
import mmap
import os
from pathlib import Path
import resource
import socket
import struct
import subprocess
import sys
import tempfile

SLOPGFX, OTHER = (Path(name).resolve() for name in sys.argv[1:3])
HELLO, CONFIGURE, PRESS, COMMIT, RELEASE, ACTIVATE, CLOSE = range(1, 8)
FIELD_KEY, FIELD_COMMIT = 25, 27
MAX_W, MAX_H = 4096 - 4, 2160 - 36 - 38
SLOT = MAX_W * MAX_H * 4
W, H = 356, 182
POLISH = 1 << 31  # in the counter's state
KEY_A = 30
# slopgfx opens windows only for an ordinary user. Group 0 may enter /root.
USER = {"user": 65534, "group": 0, "extra_groups": []} if os.geteuid() == 0 else {}
LAUNCH = """import os, sys
os.dup2(int(sys.argv[1]), 3)
os.dup2(int(sys.argv[2]), 4)
os.execv(sys.argv[3], sys.argv[3:])
"""
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"slopgfx-program-test: FAIL: {what}")


def refused(status, message, *args, files=3):
    result = subprocess.run(
        [SLOPGFX, *args], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30,
        preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_NOFILE, (files, files)), **USER)
    check(result.returncode == status and not result.stdout and message in result.stderr,
          f"{args}: status {result.returncode}, {result.stdout!r}, {result.stderr!r}")


def refusals():
    usage = "usage: slopgfx info\n"
    for args in ((), ("unknown",), ("info", "x"), ("login",), ("mode", "x"), ("clear",),
                 ("clear", "ff0000", "--hold", "3601"), ("text",), ("text", "x", "--hold"),
                 ("image",), ("image", "x", "--scale", "17"), ("view", "x", "--fit"),
                 ("demo", "x"), ("bench", "--fast"), ("desktop", "/bin/slopsh"),
                 ("desktop", "--control", "3", "true"), ("desktop", "bars", "bars", "bars")):
        refused(2, usage, *args)
    refused(2, "colour must be six hexadecimal digits", "clear", "ff000g")
    refused(2, "TEXT must come before the options", "text", "--scale", "2")
    refused(2, "scale must be 1..16", "text", "x", "--scale", "17")
    # Right arguments, but no device can be opened.
    for args in (("info",), ("clear", "ff0000"), ("text", "x"), ("text", "--", "--x"), ("demo",)):
        refused(1, "slopgfx: /dev/fb0: ", *args)
    refused(1, "slopgfx: /dev/tty0: ", "mode")
    for args in (("desktop",), ("desktop", "--kms", "bars"), ("bench",)):
        refused(1, "slopgfx: desktop requires free active tty1", *args)
    with tempfile.NamedTemporaryFile() as image:
        image.write(b"no image")
        image.flush()
        os.chmod(image.name, 0o644)
        for command in ("image", "view"):
            refused(1, "slopgfx: expected a P6 PPM, PNG or BMP image", command, image.name,
                    files=4)
            refused(1, "/none: No such file or directory", command, "/none", files=4)


class Client:
    """One window of a program, from the desktop's side."""

    def __init__(self, program, app):
        self.name = f"{program.name} {app}"
        self.sock, other = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.sock.settimeout(30)
        pool = os.memfd_create("display", os.MFD_CLOEXEC | os.MFD_ALLOW_SEALING)
        os.ftruncate(pool, 2 * SLOT)
        fcntl.fcntl(pool, fcntl.F_ADD_SEALS,
                    fcntl.F_SEAL_SHRINK | fcntl.F_SEAL_GROW | fcntl.F_SEAL_SEAL)
        self.pixels = mmap.mmap(pool, 2 * SLOT, prot=mmap.PROT_READ)
        # Above 3 and 4, which the launcher overwrites.
        ends = [fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 10) for fd in (other.fileno(), pool)]
        self.process = subprocess.Popen([sys.executable, "-I", "-c", LAUNCH, *map(str, ends),
                                         program, app], pass_fds=ends, env={}, **USER)
        for fd in (*ends, pool):
            os.close(fd)
        other.close()
        self.serial = self.front = 0
        check(self.receive()[:4] == (HELLO, 1, 3, 3), f"{self.name}: no greeting")

    def receive(self):
        packet = self.sock.recv(4096)
        check(len(packet) >= 24, f"{self.name} ended")
        size, op, version, serial, x, y = struct.unpack_from("<6I", packet)
        check(size == len(packet) and version == (op != HELLO), f"{self.name}: {packet[:24]}")
        return op, serial, x, y, packet[24:]

    def send(self, op, serial, x=0, y=0):
        self.sock.send(struct.pack("<6I", 24, op, 1, serial, x, y))

    def ask(self, op, x=0, y=0):
        """Send one event. The state the window reports, its text and its pixels."""
        if op == CONFIGURE:
            self.width, self.height = x, y
        self.serial += 1
        self.send(op, self.serial, x, y)
        kind, serial, slot, state, text = self.receive()
        check(kind in (COMMIT, FIELD_COMMIT) and serial == self.serial
              and slot == (self.serial - 1) % 2, f"{self.name}: a wrong commit")
        start = slot * SLOT
        frame = self.pixels[start:start + self.width * self.height * 4]
        if self.front:
            self.send(RELEASE, self.front, slot ^ 1)
        self.front = serial
        return state, text, frame

    def close(self, op=CLOSE, x=0, y=0, status=0):
        self.send(op, self.serial + 1, x, y)
        found = self.process.wait(30)
        check(found == status, f"{self.name}: status {found} at the end, not {status}")
        self.sock.close()
        self.pixels.close()


def window(program, app, events):
    client = Client(program, app)
    frames = [client.ask(*event) for event in events]
    client.close()
    return frames


def windows():
    size, larger = (CONFIGURE, W, H), (CONFIGURE, 900, 500)
    sessions = {
        "counter": (size, (PRESS, W // 2, 120), (PRESS, W - 40, 70), larger, (ACTIVATE,)),
        "palette": (size, (PRESS, 80, 140), larger, (ACTIVATE,)),
        "bars": (size, (ACTIVATE,), larger),
        "fields": (size, (FIELD_KEY, KEY_A), larger, (FIELD_KEY, KEY_A)),
        "pad": (size, (FIELD_KEY, KEY_A), (ACTIVATE,), larger),
    }
    found = {}
    for app, events in sessions.items():
        found[app] = window(SLOPGFX, app, events)
        for number, (own, other) in enumerate(zip(found[app], window(OTHER, app, events))):
            check(own == other, f"{app}: the two builds differ after event {number}")
        images = [frame for _, _, frame in found[app]]
        check(len(set(images)) == len(images) and all(len(set(struct.iter_unpack("<I", image))) > 2
                                                      for image in images),
              f"{app}: an event did not change the window, or it is empty")
    states = [state for state, _, _ in found["counter"]]
    check(states == [0, 1, 1 | POLISH, 1 | POLISH, 2 | POLISH], f"the counter's states: {states}")
    texts = [text[:4] for _, text, _ in found["fields"]]
    check(texts == [bytes(4), b"a\0\0\0", b"a\0\0\0", b"a\0a\0"], f"the field's text: {texts}")
    # An event before the size is a broken desktop.
    Client(SLOPGFX, "counter").close(PRESS, W, H, status=1)


if __name__ == "__main__":
    refusals()
    windows()
    print(f"slopgfx-program-test: PASS ({checks} checks)")
