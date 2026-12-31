#!/usr/bin/env python3
"""Drive the QEMU bochs-drm framebuffer and slopgfx (display workstream, G0/G1a).

The image loads the booting kernel's bochs module before the serial shell. The test
checks /dev/fb0, runs `slopgfx info`, fills the screen red with `slopgfx clear`,
captures a QMP screendump and asserts the pixels, then powers off. No window is needed.
"""

import base64
import json
import os
import re
import select
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
KERNEL = os.environ.get("KERNEL", "")
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "gfx-initramfs.cpio"))
RUN_TARGET = os.environ.get("RUN_TARGET") or "run-gfx"
TIMEOUT = float(os.environ.get("TIMEOUT") or "240")
OUT = Path(os.environ.get("CONSOLE_TEST_OUT") or BUILD)
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = OUT / "reports" / f"gfx-console-{STAMP}.txt"
LOG = OUT / "logs" / f"gfx-console-{STAMP}.log"
# A short private directory avoids the 108-byte AF_UNIX limit and spaces in BUILD.
QMP_DIR = Path(tempfile.mkdtemp(prefix="slop-gfx-qmp-"))
QMP_SOCKET = QMP_DIR / "qmp.sock"
SCREENSHOT = OUT / "logs" / f"gfx-console-{STAMP}.ppm"
IMAGE_SCREENSHOT = OUT / "logs" / f"gfx-image-{STAMP}.ppm"
FIT_SCREENSHOT = OUT / "logs" / f"gfx-fit-{STAMP}.ppm"
BMP_SCREENSHOT = OUT / "logs" / f"gfx-bmp-{STAMP}.ppm"
TEXT_SCREENSHOT = OUT / "logs" / f"gfx-text-{STAMP}.ppm"
DESKTOP = OUT / "logs" / f"gfx-desktop-{STAMP}.ppm"
DRAG = OUT / "logs" / f"gfx-drag-{STAMP}.ppm"
RAISE = OUT / "logs" / f"gfx-raise-{STAMP}.ppm"
COUNTER = OUT / "logs" / f"gfx-counter-{STAMP}.ppm"

LABEL = os.environ.get("LABEL", "framebuffer and slopgfx (make run-gfx)")
PROMPT = b"slopsh$ "

checks = 0
failures = 0
kept_frames = 0
console_output = b""
booted = None
run_seconds = None


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"gfx-test: PASS: {name}")
    else:
        failures += 1
        print(f"gfx-test: FAIL: {name}", file=sys.stderr)


class Console:
    def __init__(self, process, deadline):
        self.process = process
        self.deadline = deadline
        self.output = b""
        self.seen = 0

    def read(self, seconds):
        end = min(time.monotonic() + seconds, self.deadline)
        while time.monotonic() < end:
            ready, _, _ = select.select([self.process.stdout], [], [],
                                        max(0.0, end - time.monotonic()))
            if not ready:
                break
            chunk = os.read(self.process.stdout.fileno(), 4096)
            if not chunk:
                return False
            self.output += chunk
        return True

    def wait_for(self, needle, seconds=30.0):
        end = min(time.monotonic() + seconds, self.deadline)
        open_console = True
        while True:
            index = self.output.find(needle, self.seen)
            if index >= 0:
                self.seen = index + len(needle)
                return True
            remaining = end - time.monotonic()
            if not open_console or remaining <= 0:
                return False
            open_console = self.read(min(0.2, remaining))

    def type(self, text):
        self.process.stdin.write(text)
        self.process.stdin.flush()


class QMP:
    def __init__(self, path, deadline):
        self.socket = None
        self.stream = None
        while time.monotonic() < deadline:
            try:
                self.socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.socket.connect(str(path))
                break
            except OSError:
                if self.socket is not None:
                    self.socket.close()
                self.socket = None
                time.sleep(0.1)
        if self.socket is None:
            raise OSError(f"QMP socket did not appear: {path}")
        self.socket.settimeout(10)
        self.stream = self.socket.makefile("rwb")
        self._receive()
        self.command("qmp_capabilities")

    def close(self):
        try:
            if self.stream is not None:
                self.stream.close()
            if self.socket is not None:
                self.socket.close()
        except OSError:
            pass

    def _receive(self):
        while True:
            line = self.stream.readline()
            if not line:
                raise OSError("QMP connection closed")
            message = json.loads(line)
            if "event" not in message:
                return message

    def command(self, name, arguments=None):
        request = {"execute": name}
        if arguments is not None:
            request["arguments"] = arguments
        self.stream.write((json.dumps(request) + "\n").encode())
        self.stream.flush()
        response = self._receive()
        if "error" in response:
            raise OSError(f"QMP {name}: {response['error']}")
        return response

    def screendump(self, path):
        self.command("screendump", {"filename": str(path)})


def accelerator(output):
    marker = b"run: accelerator: "
    index = output.find(marker)
    if index < 0:
        return "unknown"
    end = output.find(b"\n", index)
    return output[index + len(marker):end if end >= 0 else len(output)].decode(
        "ascii", "replace").strip()


def booted_image(output):
    match = re.search(rb"run: booting \S+ with (\S+) \(Ctrl-A X", output)
    return match.group(1).decode("utf-8", "replace") if match else None


def same_file(a, b):
    return a is not None and os.path.realpath(a) == os.path.realpath(b)


def ppm_pixels(path):
    """Return (is P6, width, height, pixel bytes) for a binary PPM."""
    try:
        data = path.read_bytes()
    except OSError:
        return False, 0, 0, b""
    parts = data.split(b"\n", 3)
    if len(parts) != 4 or parts[0] != b"P6":
        return False, 0, 0, b""
    try:
        width, height = (int(value) for value in parts[1].split())
    except ValueError:
        return False, 0, 0, b""
    pixels = parts[3]
    if width <= 0 or height <= 0 or len(pixels) < width * height * 3:
        return False, 0, 0, b""
    return True, width, height, pixels


def ppm_pixel(path, x, y):
    ok, width, height, pixels = ppm_pixels(path)
    if not ok or x < 0 or y < 0 or x >= width or y >= height:
        return None
    index = (y * width + x) * 3
    return tuple(pixels[index:index + 3])


def check_sessions(console, clients):
    paths = b"".join(b" /proc/" + pid + b"/stat" for pid in clients)
    console.type(b"echo gfx-shell=$$; cat /proc/$$/stat" + paths + b"; echo gfx-end\n")
    if not console.wait_for(b"\ngfx-shell=", 4):
        raise OSError("missing serial shell pid")
    offset = console.seen
    if not console.wait_for(b"\ngfx-end", 4):
        raise OSError("missing desktop session records")
    shell, *records, _ = console.output[offset:console.seen].splitlines()
    if not shell.isdigit() or len(records) != 1 + len(clients):
        raise OSError("invalid desktop session records")

    def session(pid, record):
        # proc_pid_stat(5): comm can contain spaces and closing parentheses.
        match = re.match(pid + rb" \(.*\) \S \d+ \d+ ([1-9]\d*) (-?\d+) ", record)
        if not match:
            raise OSError("invalid process stat record")
        return int(match[1]), int(match[2])  # session and tty_nr

    shell_sid, _ = session(shell, records[0])
    for pid, record in zip(clients, records[1:]):
        sid, tty = session(pid, record)
        check(f"client {int(pid)} outside serial shell session", sid != shell_sid)
        check(f"client {int(pid)} has no controlling terminal", tty == 0)


def ppm_red(path):
    ok, width, height, _ = ppm_pixels(path)
    if not ok:
        return False, 0, 0, False
    red = True
    for x, y in ((0, 0), (width // 2, height // 2), (width - 1, height - 1)):
        pixel = ppm_pixel(path, x, y)
        if pixel is None or pixel[0] < 0xfe or pixel[1] > 1 or pixel[2] > 1:
            red = False
    return True, width, height, red


def keep_frame(path):
    """Keep the last frame of a failed check; later checks overwrite the original."""
    global kept_frames
    kept_frames += 1
    kept = OUT / "logs" / f"gfx-failed-{STAMP}-{kept_frames}.ppm"
    try:
        kept.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, kept)
    except OSError as error:
        print(f"gfx-test: cannot keep the screenshot: {error}", file=sys.stderr)
        return
    print(f"gfx-test: the next check failed on this screen: {kept}", file=sys.stderr)


def capture_frame(qmp, path, expected, deadline, keep=keep_frame):
    path.unlink(missing_ok=True)  # After the deadline, an old frame would be kept as this one.
    while time.monotonic() < deadline:
        qmp.screendump(path)
        if all(ppm_pixel(path, x, y) == rgb for x, y, rgb in expected):
            return True
        time.sleep(0.08)
    keep(path)
    return False


def test_delayed_frame():
    # Serial readiness can precede the QMP scanout by one or more frames.
    stale = b"\0\0\0"*2
    partial = b"\xff\0\0\0\0\0"
    complete = b"\xff\0\0\0\x80\x7f"

    class Display:
        def __init__(self, *frames):
            self.frames = frames
            self.captures = 0

        def screendump(self, path):
            frame = self.frames[min(self.captures, len(self.frames)-1)]
            self.captures += 1
            path.write_bytes(b"P6\n2 1\n255\n" + frame)

    path = QMP_DIR / "delayed.ppm"
    expected = [(0, 0, (255, 0, 0)), (1, 0, (0, 128, 127))]
    display = Display(stale, partial, complete)
    check("capture waits through stale and partially updated frames",
          capture_frame(display, path, expected, time.monotonic()+1) and
          display.captures == 3)
    stuck = Display(partial)
    kept = []
    check("capture times out on a permanently partial frame and keeps it",
          not capture_frame(stuck, path, expected, time.monotonic()+0.2,
                            lambda frame: kept.append(frame.read_bytes())) and
          stuck.captures > 0 and kept == [b"P6\n2 1\n255\n" + partial])
    kept.clear()
    check("a check after the time limit does not keep the frame of an earlier one",
          path.exists() and
          not capture_frame(stuck, path, expected, time.monotonic()-1,
                            lambda frame: kept.append(frame.exists())) and kept == [False])


def start_login(console, qmp, x, y):
    console.type(b"slopgfx login &\n")
    if not console.wait_for(b"slopgfx: login renderer=", 6):
        raise OSError("missing login renderer")
    start = console.seen
    if not console.wait_for(b"\n", 2):
        raise OSError("missing prompt pid")
    pids = re.fullmatch(rb"([0-9]+) prompt=([0-9]+)", console.output[start:console.seen].strip())
    if not pids or min(map(int, pids.groups())) <= 1:
        raise OSError("invalid login pids")
    check("login opens with the user field focused",
          capture_frame(qmp, COUNTER, [(x-175, y-53, (118,235,206))],
                        min(console.deadline, time.monotonic()+4)))
    return pids.groups()


def supervisor_death(console, qmp, width, height):
    # Run last: SIGKILL prevents the supervisor from restoring KD_TEXT.
    renderer, prompt = start_login(console, qmp, width//2, height//2)
    console.type(b"slopbox kill -9 $!; wait $!; echo killed=$?\n")
    check("login supervisor killed", console.wait_for(b"killed=137", 5))
    for pid in (prompt, renderer):
        gone = False
        for attempt in range(10):
            tag = b"probe-" + pid + b"-" + str(attempt).encode() + b"="
            console.type(b"slopbox kill -0 " + pid + b"; echo " + tag + b"$?\n")
            gone = console.wait_for(tag + b"1", 0.4)
            if gone:
                break
        check(f"login process {pid!r} exited without keyboard input", gone)


def desktop_test(console, qmp, width, height):
    def renderer_pid(ready):
        if not console.wait_for(b"slopgfx: " + ready + b" renderer=", 8):
            raise OSError("missing readiness message: " + ready.decode())
        start = console.seen
        if not console.wait_for(b"\n", 2):
            raise OSError("missing renderer pid")
        pid = console.output[start:console.seen].strip()
        if not pid.isdigit() or int(pid) <= 1:
            raise OSError("invalid renderer pid")
        return pid

    pointer = [0, 0]

    def start(apps=b""):
        pointer[:] = width//2, height//2  # Each desktop starts with it centred.
        console.type(b"slopgfx desktop" + apps + b" &\n")
        return renderer_pid(b"desktop ready")

    def start_viewer():
        console.type(b"slopgfx view /etc/slop/test.ppm --background 112233 &\n")
        return renderer_pid(b"viewer ready 4x2")

    def key(*names):
        qmp.command("send-key", {"keys": [{"type": "qcode", "data": name}
                                          for name in names], "hold-time": 20})

    def snapshot(path, expected):
        deadline = min(console.deadline, time.monotonic() + 4)
        return capture_frame(qmp, path, expected, deadline)

    def finish(status, session="desktop"):
        console.type(b"wait $!; echo desktop-status=$?; slopgfx mode\n")
        check(f"{session} exits with {status} and restores text",
              console.wait_for(f"desktop-status={status}".encode(), 6) and
              console.wait_for(b"slopgfx: mode text", 4))

    def start_clients(apps=b"", count=2):
        renderer = start(apps)
        if not console.wait_for(b"slopgfx: clients=", 2):
            raise OSError("missing client list")
        offset = console.seen
        if not console.wait_for(b"\n", 2):
            raise OSError("incomplete client list")
        clients = console.output[offset:console.seen].strip().split(b",")
        if (len(clients) != count or len(set(clients + [renderer])) != count+1 or
                not all(p.isdigit() and int(p) > 1 for p in clients)):
            raise OSError("invalid client pids")
        return clients

    def script_barrier(clients):
        # slopsh history suggestions can echo the literal "barrier=$$".
        # The prompt can share the line with the output, so accept only digits.
        end = time.monotonic() + 4
        while console.wait_for(b"barrier=", max(0.0, end - time.monotonic())):
            offset = console.seen
            if not console.wait_for(b"\n", 2):
                raise OSError("missing script pid")
            script = console.output[offset:console.seen].strip()
            if script.isdigit():
                if int(script) <= 1 or script in clients:
                    raise OSError("invalid script pid")
                return script
            console.seen = offset
        raise OSError("script barrier not reached")

    console.type(b"slopgfx view /etc/slop/test.ppm --hold 1; echo bad-view=$?\n")
    check("viewer rejects timed display options", console.wait_for(b"bad-view=2", 5))
    start_viewer()
    x, y = width//2, height//2
    bg, red, lime, sky = (17,34,51), (255,0,0), (0,255,0), (0,0,255)
    check("viewer opens fitted with controls",
          snapshot(COUNTER, [(1, 1, bg), (1, y-1, red), (1, height-1, (16,24,39))]))
    key("h")
    check("viewer can hide controls", snapshot(COUNTER, [(1, height-1, bg)]))
    key("equal")
    check("viewer zooms about the image centre", snapshot(COUNTER, [(1, 1, lime), (x, 1, sky)]))
    key("right")
    check("viewer pans right", snapshot(COUNTER, [(x-width//8, 1, sky)]))
    key("home")
    check("viewer recentres", snapshot(COUNTER, [(x-width//8, 1, lime)]))
    key("1")
    check("viewer actual size preserves the background",
          snapshot(COUNTER, [(x-3, y-1, bg), (x-2, y-1, red), (x-1, y-1, lime)]))
    key("f")
    check("viewer returns to fit", snapshot(COUNTER, [(1, y-1, red)]))
    key("esc")
    finish(0, "viewer Esc")
    console.type(b"slopgfx view /etc/slop/alpha.bmp --background 0000ff &\n")
    check("viewer presents the blended BMP", console.wait_for(b"slopgfx: viewer ready 3x1", 8)
          and snapshot(COUNTER, [(x, y, (0,128,127))]))
    console.type(b"slopbox kill -TERM $!\n")
    finish(143, "viewer SIGTERM")
    pid = start_viewer()
    console.type(b"slopbox kill -KILL " + pid + b"\n")
    finish(137, "viewer renderer SIGKILL")
    start_viewer()
    key("q")
    finish(0, "viewer Q after renderer death")
    console.type(b"slopgfx view /etc/slop/alpha.png --background 0000ff &\n")
    check("viewer decodes split-IDAT RGBA PNG over blue",
          console.wait_for(b"slopgfx: viewer ready 3x1", 8) and
          snapshot(COUNTER, [(1, y, red), (x, y, (0,128,127)), (width-2, y, sky)]))
    key("q")
    finish(0, "PNG viewer Q")

    clients = start_clients()
    check_sessions(console, clients)
    x, y = width//2, height//2
    purple = (0x96, 0x52, 0xdf)
    blue, green = (147, 197, 253), (65, 224, 176)
    check("desktop shows both title bars and pointer", snapshot(DESKTOP, [
        (x-306, y-166, (8, 127, 133)), (x-46, y-14, purple),
        (x, y, (2, 8, 23)), (x-270, y-24, blue), (x-10, y+128, blue)]))
    check("desktop sunset and foreground ridge scale to the scanout",
          snapshot(DESKTOP, [(7*width//8, 13*height//16, (255, 223, 170)),
                             (width-1, height-1, (16, 33, 62))]))
    # QEMU's PS/2 queue holds four mouse packets. When it is full, a click
    # can be lost and a move stays in QEMU until the next mouse event, even one for a
    # later desktop (#477). A packet carries at most 127 pixels per axis.
    def send_move(dx, dy):
        assert max(abs(dx), abs(dy)) <= 127
        qmp.command("input-send-event", {"events": [
            {"type": "rel", "data": {"axis": "x", "value": dx}},
            {"type": "rel", "data": {"axis": "y", "value": dy}}]})

    def move(dx, dy):
        """Move and wait for the pointer: then every earlier mouse event arrived too."""
        send_move(dx, dy)
        pointer[0] += dx
        pointer[1] += dy
        px, py = pointer
        ink, white = (2, 8, 23), (255, 255, 255)
        check(f"pointer arrives at {px},{py}",
              snapshot(COUNTER, [(px, py, ink), (px, py+13, ink), (px+1, py+13, white),
                                 (px+12, py+13, white), (px+13, py+13, ink)]))

    def button(down):
        qmp.command("input-send-event", {"events": [
            {"type": "btn", "data": {"button": "left", "down": down}}]})

    button(True)
    move(-100, -60)
    button(False)
    check("PS/2 drag moves the front window and uncovers the desktop",
          snapshot(DRAG, [(x-146, y-74, purple), (x-100, y-60, (2, 8, 23)),
                          (x+286, y+100, (11, 22, 43))]))
    move(-100, -92)
    button(True)
    move(80, 50)
    button(False)
    check("release, raise and drag the rear window over the front",
          snapshot(RAISE, [(x-226, y-116, (8, 127, 133)),
                           (x-146, y-74, (25, 38, 64)),
                           (x+150, y-74, purple)]))
    # The desktop ignores Alt-Tab during a drag, and the keyboard has its own queue.
    # These moves arrive after the release, so the drag is over.
    move(1, 0)
    move(-1, 0)
    key("alt", "tab")
    check("Alt-Tab brings the other client forward and moves the focus marker",
          snapshot(COUNTER, [(x-134, y-62, (255, 255, 255)), (x-146, y-74, purple)]))
    key("ret")
    check("Enter activates only the focused counter",
          snapshot(COUNTER, [(x-190, y+30, blue), (x+150, y+82, green)]))
    key("alt", "tab")
    check("Alt-Tab restores first window focus",
          snapshot(COUNTER, [(x-214, y-104, (255, 255, 255))]))
    console.type(b"slopbox kill -19 " + clients[1] + b"; echo stopped=$?\n")
    check("stop the second client", console.wait_for(b"stopped=0", 3))
    move(0, 80)
    move(0, 64)
    button(True)
    button(False)
    check("first client commits a new frame while second is stopped",
          snapshot(COUNTER, [(x-190, y+30, green), (x+150, y+82, green)]))
    console.type(b"slopbox kill -KILL " + clients[1] + b"\n")
    check("client death exposes wallpaper without taking down its sibling",
          snapshot(COUNTER, [(x+150, y-74, (11, 22, 43)), (x-190, y+30, green)]))
    button(True)
    button(False)
    check("surviving client reuses its released buffer",
          snapshot(COUNTER, [(x-190, y+30, blue)]))
    move(115, -72)
    move(115, -72)
    button(True)
    button(False)
    check("server close control removes the remaining window",
          snapshot(COUNTER, [(x-226, y-116, (11, 22, 43))]))
    key("f2")
    finish(0)
    clients = start_clients()
    check("both clients drew before SIGTERM", snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, blue)]))
    console.type(b"slopbox kill -15 " + clients[1] + b"\n")
    check("SIGTERM closes one counter and leaves the other visible",
          snapshot(COUNTER, [(x-270, y-24, blue), (x+150, y+128, (11, 22, 43))]))
    key("alt", "f4")
    check("Alt-F4 closes the focused survivor",
          snapshot(COUNTER, [(x-270, y-24, (11, 22, 43))]))
    key("f1")
    check("launcher opens after the last client exits",
          snapshot(COUNTER, [(8, 80, (8, 127, 133))]))
    key("ret")
    first = ((width-360)//7+40, 36+(height-256)//7+146)
    check("launcher starts a fresh counter in the retired slot",
          snapshot(COUNTER, [(*first, blue)]))
    key("alt", "f9")
    check("Alt-F9 minimises and leaves a task button",
          snapshot(COUNTER, [(126, 33, (146, 166, 189))]))
    key("alt", "1")
    check("Alt-1 restores the hidden counter",
          snapshot(COUNTER, [(126, 33, (118, 235, 206)), (*first, blue)]))
    key("ret")
    check("restored counter still accepts input", snapshot(COUNTER, [(*first, green)]))
    key("f2")
    finish(0)
    start_clients()
    key("f1")
    check("launcher highlights the first application",
          snapshot(COUNTER, [(8, 80, (8, 127, 133))]))
    check("launcher shows the folder and note icons alongside the active Counter task",
          snapshot(COUNTER, [(18, 284, (252, 211, 115)), (18, 324, (186, 230, 253)),
                             (150, 11, (118, 235, 206))]))
    key("ret")
    third = (3*(width-360)//7+40, 36+3*(height-256)//7+146)
    check("a third concurrent client commits its frame",
          snapshot(COUNTER, [(*third, blue), (3*(width-360)//7+4, third[1]-142, (8, 127, 133))]))
    key("ret")
    check("third client has keyboard focus", snapshot(COUNTER, [(*third, green)]))
    key("alt", "f4")
    check("closing the third client returns focus to the second",
          snapshot(COUNTER, [(126+min(176, (width-120)//6), 33, (118, 235, 206)),
                             (x-10, y+128, blue)]))
    key("f2")
    finish(0)
    clients = start_clients()
    check("both windows visible before timed close",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, blue)]))
    console.type(b"slopbox kill -19 " + clients[1] + b"; echo frozen=$?\n")
    check("stop focused client before Alt-F4", console.wait_for(b"frozen=0", 3))
    key("alt", "f4")
    check("stopped client loses its window on timeout",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, (11, 22, 43))]))
    key("ret")
    check("keyboard focus returns to sibling after timed close",
          snapshot(COUNTER, [(x-270, y-24, green)]))
    key("f2")
    finish(0)
    start_clients()
    check("initial counter frame before resize",
          snapshot(COUNTER, [(x-10, y+128, blue), (x+330, y+128, (11, 22, 43))]))
    move(100, 96)
    move(100, 96)
    move(100, 0)
    button(True)
    move(80, 60)
    button(False)
    check("corner drag extends the client button and the server frame",
          snapshot(COUNTER, [(x+330, y+128, blue), (x+389, y+220, purple)]))
    move(-50, -122)
    button(True)
    button(False)
    check("newly exposed button receives local input",
          snapshot(COUNTER, [(x+340, y+156, green)]))
    move(6, -65)
    move(0, -65)
    button(True)
    button(False)
    check("title control maximises below the desktop panel and preserves count",
          snapshot(COUNTER, [(4, 4, (25, 38, 64)), (4, 40, purple),
                             (40, 180, green), (width-1, height-1, purple)]))
    key("alt", "f10")
    check("Alt-F10 restores the exact resized window and exposes sibling",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-46, y-14, purple),
                             (x+340, y+156, green), (x+389, y+220, purple)]))
    move(0, 65)
    move(-6, 65)
    move(50, 122)
    button(True)
    move(-120, -100)
    button(False)
    check("shrink clamps to minimum, preserves count and exposes wallpaper",
          snapshot(COUNTER, [(x+330, y+128, (11, 22, 43)), (x-10, y+128, green),
                             (x+309, y+180, purple)]))
    key("f2")
    finish(0)
    console.type(b"slopgfx desktop counter /bin/slopgfx; echo bad-app=$?; slopgfx mode\n")
    check("unknown app path rejected before taking the VT",
          console.wait_for(b"bad-app=2", 4) and console.wait_for(b"slopgfx: mode text", 4))
    coral, yellow = (255, 128, 102), (255, 206, 101)
    start_clients(b" counter palette")
    check("mixed session has a counter and a palette",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-15, y+52, coral)]))
    key("ret")
    check("Enter cycles only the focused palette",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-15, y+52, yellow)]))
    move(86, 74)
    move(0, 74)
    button(True)
    button(False)
    check("palette swatch click updates preview",
          snapshot(COUNTER, [(x-15, y+52, green)]))
    key("alt", "f4")
    check("closing palette uncovers its sibling",
          snapshot(COUNTER, [(x-15, y+52, (11, 22, 43)), (x-270, y-24, blue)]))
    key("ret")
    check("surviving counter still responds after palette exits",
          snapshot(COUNTER, [(x-270, y-24, green)]))
    key("f2")
    finish(0)
    start_clients(b" palette", 1)
    check("single app is centred with a fresh palette",
          snapshot(COUNTER, [(x-150, y-40, coral), (x-270, y-24, (11, 22, 43))]))
    key("f2")
    finish(0)
    def type_keys(*chars):
        for ch in chars:
            key("spc" if ch == " " else ch)
            time.sleep(0.045)

    def terminal_output(left, top, digits):
        shapes = {"Ł": [16, 18, 28, 24, 16, 31], "4": [2, 6, 10, 18, 31, 2],
                  "2": [14, 17, 1, 2, 4, 31], "é": [2, 4, 0, 14, 31, 16, 14],
                  "7": [31, 1, 2, 4, 8, 8], "6": [14, 16, 30, 17, 17, 14],
                  "5": [31, 16, 30, 1, 1, 30], "3": [30, 1, 14, 1, 1, 30],
                  "0": [14, 17, 19, 21, 25, 14], "1": [4, 12, 4, 4, 4, 14]}
        deadline = min(console.deadline, time.monotonic()+4)
        COUNTER.unlink(missing_ok=True)
        while time.monotonic() < deadline:
            qmp.screendump(COUNTER)
            ok, stride, _, pixels = ppm_pixels(COUNTER)
            if ok:
                for row in range(10):
                    def lit(i, j):
                        pos = 3*((top+row*16+j*2)*stride + left+i*2)
                        return pixels[pos:pos+3] != bytes((16, 24, 39))
                    if all(lit(k*6+i, j) == bool(bits & (16 >> i))
                           for k, digit in enumerate(digits)
                           for j, bits in enumerate(shapes[digit]) for i in range(5)):
                        return True
            time.sleep(0.08)
        keep_frame(COUNTER)
        return False

    def login_exit(mark, status, message=None):
        finish(status)
        output = console.output[mark:]
        check("no desktop or spurious device error",
              b"desktop ready" not in output and b"desktop requires" not in output and
              b"slopgfx: renderer:" not in output and
              (message in output if message else b"Login incorrect" not in output))

    for _ in range(3):
        start_login(console, qmp, x, y)
        console.type(b"slopbox kill -TERM $!\n")
        finish(143)
    mark = len(console.output)
    _, prompt = start_login(console, qmp, x, y)
    console.type(b"slopbox kill -9 " + prompt + b"\n")
    login_exit(mark, 1, b"slopgfx: login failed")
    mark = len(console.output)
    start_login(console, qmp, x, y)
    key("esc")
    login_exit(mark, 0)
    for chars in (["a"]*28, [*"alice", "ret"] + ["a"]*129):
        mark = len(console.output)
        start_login(console, qmp, x, y)
        type_keys(*chars)
        login_exit(mark, 1, b"slopgfx: Login incorrect")

    for user, password, allowed in (("alice", "wrong", False), ("root", "rootpw", False),
                                    ("locked", "secret", False), ("expired", "secret", False),
                                    # Correct password, but only console login can run passwd.
                                    ("renew", "secret", False),
                                    ("alice", "secret", True)):
        mark = len(console.output)
        start_login(console, qmp, x, y)
        if allowed:
            # Move to Apps in short PS/2 steps and click before authentication.
            # The greeter shows no pointer. An answer from the serial shell means
            # that the guest's only CPU has taken the mouse interrupts before it.
            def drained():
                console.type(b"echo mouse-taken=$?\n")
                if not console.wait_for(b"mouse-taken=0", 5):
                    raise OSError("the guest did not take the mouse events")

            for _ in range(max(x, y)//100+1):
                send_move(-100, -100)
                drained()
            send_move(45, 16)
            button(True)
            button(False)
            drained()
        type_keys(*user, "ret", *password)
        check("password field shows masked cells",
              snapshot(COUNTER, [(x-175, y+19, (118,235,206)),
                                 (x-163, y+34, (255,255,255)),
                                 (x-155, y+34, (11,22,43))]))
        vcs = len(console.output)
        console.type(b"cat /dev/vcs1; echo vcs-result=$?\n")
        check("tty1 snapshot contains no typed password",
              console.wait_for(b"vcs-result=0", 5) and
              password.encode() not in console.output[vcs:console.seen])
        key("ret")
        if not allowed:
            check(f"login rejects {user} with a generic error",
                  snapshot(COUNTER, [(x-195, y-129, (253,164,175))]))
            login_exit(mark, 1, b"slopgfx: Login incorrect")
            if user == "renew":
                check("mandatory renewal never starts passwd or discloses account state",
                      b"Current password:" not in console.output[mark:] and
                      b"Password change required" not in console.output[mark:])
            check("denied login starts no desktop and never echoes a password",
                  b"desktop ready" not in console.output[mark:] and
                  password.encode() not in console.output[mark:])
            continue
        check("authenticated session starts its terminal",
              console.wait_for(b"slopgfx: desktop ready renderer=", 10) and
              console.wait_for(b"slopgfx: clients=", 3) and
              password.encode() not in console.output[mark:])
        key("alt", "f10")
        check("authenticated terminal is visible",
              snapshot(COUNTER, [(5, 74, (16,24,39))]))
        check("login movement and Apps click were discarded",
              snapshot(COUNTER, [(4, 4, (25,38,64)), (x, y, (2,8,23))]))
        type_keys(*"id", " ", "minus", "u", "ret")
        check("authenticated terminal runs under Alice's uid", terminal_output(6, 76, "1000"))
        # Capture full lines in the disposable guest home, including the kernel's
        # supplementary group list (id folds a duplicate primary GID).
        for command, name in (("id", "i"), ("env", "e"), ("cat /proc/self/status", "s")):
            type_keys(*("slash" if c == "/" else c for c in command))
            key("shift", "dot")
            time.sleep(0.045)
            type_keys(name, "ret")
        type_keys(*"echo 42", "ret")
        check("session probes completed", terminal_output(6, 76, "42"))
        key("ctrl", "alt", "f2")  # changes the console elsewhere, and must not end the desktop
        type_keys(*"echo 62", "ret")
        check("Ctrl-Alt-F2 does nothing", terminal_output(6, 76, "62"))
        # The kernel does not scroll a console in graphics mode, so all this ends up in its last row.
        console.type(b"seq 90 >/dev/tty1; echo leftover-line >/dev/tty1; cat /dev/vcs1; echo row=$?\n")
        begin = console.seen
        check("a line was written behind the desktop", console.wait_for(b"row=0", 5) and
              b"leftover-line" in console.output[begin:console.seen].rsplit(b"echo row=", 1)[-1])
        begin = len(console.output)
        console.type(b"cat /home/alice/i /home/alice/e; grep Groups: /home/alice/s; echo read=$?\n")
        check("read session probes", console.wait_for(b"read=0", 5))
        lines = console.output[begin:console.seen].splitlines()
        check("Alice's primary and supplementary groups",
              b"uid=1000(alice) gid=1000(alice) groups=1000(alice)" in lines and
              any(line.rstrip() == b"Groups:" for line in lines))
        for field in (b"HOME=/home/alice", b"PWD=/home/alice", b"USER=alice",
                      b"LOGNAME=alice", b"SHELL=/bin/slopsh", b"TERM=slopterm",
                      b"PATH=/home/alice/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin"):
            check(f"login environment {field!r}", field in lines)
        key("f2")
        finish(0)
        console.type(b"cat /dev/vcs1; echo row=$?\n")
        begin = console.seen
        check("no line from behind the desktop is left on the console",
              console.wait_for(b"row=0", 5) and b"leftover-line" not in console.output[begin:console.seen])

    # Refusals reach the journal from login-verify (D-239), as from a console login.
    begin = len(console.output)
    console.type(b"sloplog -u login -n 20; echo journal=$?\n")
    check("read the login journal", console.wait_for(b"journal=0", 5))
    for entry in (b"authentication failure for 'alice'", b"account is locked for 'locked'",
                  b"account expired for 'expired'", b"password change required for 'renew'",
                  b"desktop account not permitted for 'root'"):
        check(f"journal entry {entry!r}", entry in console.output[begin:console.seen])

    # A check program that is missing or lies opens no session, even for the right
    # password. tests/slopgfx/login.py has the other wrong answers.
    def alice_login():
        start_login(console, qmp, x, y)
        type_keys(*"alice", "ret", *"secret", "ret")

    def fake_check(body):
        console.type(b"printf '#!/bin/slopsh\\n" + body + b"\\n' >/bin/login-verify; "
                     b"chmod 755 /bin/login-verify; echo fake=$?\n")
        if not console.wait_for(b"fake=0", 5):
            raise OSError("cannot replace login-verify")

    mark = len(console.output)
    console.type(b"mv /bin/login-verify /bin/verify-real; slopgfx login; echo missing=$?; slopgfx mode\n")
    check("nobody is asked for a password when login-verify is missing",
          console.wait_for(b"missing=1", 5) and console.wait_for(b"slopgfx: mode text", 4) and
          b"slopgfx: login failed: the program /bin/login-verify is missing" in console.output[mark:] and
          b"login renderer=" not in console.output[mark:])
    for name, answer in (("claims uid 0", (0, 1000)), ("claims gid 0", (1000, 0)),
                         ("claims the demo uid", (65534, 1000)),
                         ("answers one byte too many", (1000, 1000, b"x"))):
        data = struct.pack("=II", *answer[:2]) + b"".join(answer[2:])
        console.type(b"echo " + base64.b64encode(data) +
                     b" | base64 -d >/tmp/answer; echo answer=$?\n")
        check("write a false answer", console.wait_for(b"answer=0", 5))
        fake_check(b"/bin/cat /tmp/answer")
        mark = len(console.output)
        alice_login()
        login_exit(mark, 1, b"slopgfx: login failed: an error, and not a wrong password")
        check(f"no session when login-verify {name}", b"clients=" not in console.output[mark:])
    # Ending the session while the program hangs ends the program too.
    fake_check(b"echo checking=$$ >/dev/ttyS0; exec /bin/sleep 100")
    alice_login()
    if not console.wait_for(b"checking=", 6):
        raise OSError("the hanging login-verify did not start")
    begin = console.seen
    console.wait_for(b"\n", 2)
    checker = console.output[begin:console.seen].strip()
    console.type(b"slopbox kill -TERM $!\n")
    finish(143)
    console.type(b"slopbox kill -0 " + checker + b"; echo checker-gone=$?\n")
    check("a hanging login-verify ends with the session",
          checker.isdigit() and console.wait_for(b"checker-gone=1", 5))
    console.type(b"mv /bin/verify-real /bin/login-verify; echo restored=$?\n")
    check("restore login-verify", console.wait_for(b"restored=0", 5))
    start_clients(b" counter palette")
    for slot in range(3, 7):
        key("alt", "t")
        left = slot*max(0, width-972)//7+6
        top = 76+slot*max(0, height-466)//7
        task = 126+(slot-1)*min(176, (width-120)//6)
        check(f"Alt-T creates a live PTY in slot {slot}",
              snapshot(COUNTER, [(task, 33, (118, 235, 206)), (left-1, top-2, (16, 24, 39))]))
    type_keys(*"echo 42", "ret")
    check("sixth window runs slopsh", terminal_output(left, top, "42"))
    key("alt", "t")
    check("capacity opens the menu without replacing the active client",
          snapshot(COUNTER, [(8, 80, (8, 127, 133)), (task, 33, (118, 235, 206))]))
    key("esc")
    check("dismissing the menu restores the last shell",
          snapshot(COUNTER, [(4, 4, (25, 38, 64))]) and terminal_output(left, top, "42"))
    key("f2")
    finish(0)
    start_clients(b" terminal", 1)
    tx = (width-min(width, 972))//2+6
    ty = max(36, (height-min(height-36, 430))//2)+40
    check("terminal client draws a PTY window",
          snapshot(COUNTER, [(tx-1, ty-2, (16, 24, 39))]))
    type_keys(*"echo 43", "backspace", "2", "ret")
    check("edited slopsh command prints 42 in the terminal",
          terminal_output(tx, ty, "42"))
    key("alt", "f10")
    check("maximised terminal retains shell output", terminal_output(6, 76, "42"))
    type_keys(*"id", " ", "minus", "u", "ret")
    check("terminal shell runs as uid 65534", terminal_output(6, 76, "65534"))
    type_keys(*"slopbox sleep 1", "semicolon", *"echo 27", "ret")
    check("delayed PTY output repaints without another key", terminal_output(6, 76, "27"))
    type_keys(*"cat", "ret")
    time.sleep(0.15)
    key("ctrl", "c")
    time.sleep(0.15)
    type_keys(*"echo 77", "ret")
    check("Ctrl-C interrupts cat and returns to slopsh", terminal_output(6, 76, "77"))
    type_keys(*"cat ")
    key("shift", "dot")
    time.sleep(0.06)
    type_keys("slash", *"tmp", "slash", *"erase", "ret")
    time.sleep(0.15)
    key("alt_r", "l")
    time.sleep(0.06)
    type_keys("backspace", "7", "ret")
    key("ctrl", "d")
    time.sleep(0.15)
    type_keys(*"exit", "ret")
    check("shell exit closes the terminal window",
          snapshot(COUNTER, [(8, 77, (11, 22, 43))]))
    key("f2")
    finish(0)
    console.type(b"printf 'erase=['; cat /tmp/erase; echo ']'\n")
    check("canonical Backspace erases both UTF-8 bytes of ł",
          console.wait_for(b"erase=[7\r\n]\r\n", 4))
    console.type(b"echo " + b"4"*28 + "e\u0301Ł2".encode() + b" >/gfxtext; echo " +
                 "┌─┐".encode() + b" >>/gfxtext; chmod 644 /gfxtext\n")
    start_clients(b" counter terminal")
    check("terminal shares a desktop with a counter",
          snapshot(COUNTER, [(x-45, y+20, (16, 24, 39)), (x-270, y-24, blue)]))
    key("alt", "tab")
    key("ret")
    check("Enter on the counter does not go to the terminal",
          snapshot(COUNTER, [(x-270, y-24, green)]))
    key("alt", "tab")
    type_keys(*"echo 4", "left", "2", "ret")
    check("refocused terminal edits with Left and prints 24",
          terminal_output(x-44, y+22, "24"))
    type_keys(*"cat ", "slash", *"gfxtext", "ret")
    check("UTF-8 output wraps after 29 columns", terminal_output(x-44, y+22, "Ł2"))
    check("decomposed accent fits in column 29", terminal_output(x-44, y+22, "4"*28 + "é"))
    key("alt", "f10")
    check("maximise rejoins the wrapped Polish output",
          terminal_output(6, 76, "4"*28 + "éŁ2"))
    qmp.screendump(COUNTER)
    ok, stride, _, pixels = ppm_pixels(COUNTER)
    def joined(row):
        start = 3*((76+row*16+8)*stride+6)
        return (pixels[start+3*5:start+3*31] == bytes((219, 234, 254))*26 and
                pixels[start+3*4:start+3*5] == bytes((16, 24, 39)) and
                pixels[start+3*31:start+3*32] == bytes((16, 24, 39)))
    check("box drawing joins both cell boundaries", ok and any(joined(row) for row in range(12)))
    type_keys(*"echo ")
    key("shift", "alt_r", "l")
    time.sleep(0.06)
    type_keys("7", "ret")
    check("Shift-AltGr-L reaches slopsh as Ł", terminal_output(6, 76, "Ł7"))
    key("alt", "f4")
    check("closing a live terminal leaves its sibling",
          snapshot(COUNTER, [(x-270, y-24, green), (x+90, y+50, (11, 22, 43))]))
    key("f2")
    finish(0)
    start_clients(b" bars", 1)
    check("windowed framebuffer demo has gutters and scaled bars",
          snapshot(COUNTER, [(x-170, y+40, (11, 22, 43)), (x-140, y+40, (255, 255, 255)),
                             (x-100, y+40, (255, 255, 0))]))
    key("ret")
    check("Enter rotates the bars", snapshot(COUNTER, [(x-140, y+40, (255, 255, 0))]))
    move(66, 40)
    button(True)
    button(False)
    check("scaled click selects red as the first bar",
          snapshot(COUNTER, [(x-140, y+40, (255, 0, 0))]))
    key("alt", "f10")
    check("maximise preserves bar selection",
          snapshot(COUNTER, [(x-width//3, y+40, (0, 0, 255))]))
    key("f2")
    finish(0)
    start_clients(b" counter", 1)
    check("single counter starts enabled", snapshot(COUNTER, [(x-140, y+40, blue)]))
    tool = (52, 73, 104)
    key("tab")
    key("tab")
    check("Tab outlines Language before a pointer press",
          snapshot(COUNTER, [(x+6, y-4, (255, 255, 255))]))
    move(-90, -4)
    button(True)
    button(False)
    check("clicking Pause clears Language focus and disables Increment",
          snapshot(COUNTER, [(x+6, y-4, tool), (x-154, y-4, tool),
                             (x-140, y+40, (100, 116, 139))]))
    key("ret")
    move(90, 0)
    move(90, 0)
    button(True)
    button(False)
    # The new label "+ Dodaj" is shorter.
    check("Language relabels the disabled increment",
          snapshot(COUNTER, [(x-91, y+54, (100, 116, 139)), (x-140, y+40, (100, 116, 139))]))
    move(-90, 0)
    move(-90, 0)
    button(True)
    button(False)
    check("Resume preserves the value after a disabled Enter",
          snapshot(COUNTER, [(x-140, y+40, blue)]))
    key("ret")
    check("Enter works again after language change and resume",
          snapshot(COUNTER, [(x-140, y+40, green)]))
    key("tab")
    key("spc")
    check("Tab selects Pause and Space disables increment",
          snapshot(COUNTER, [(x-154, y-4, (255,255,255)), (x-140, y+40, (100,116,139))]))
    key("shift", "tab")
    check("reverse Tab skips disabled increment and outlines language",
          snapshot(COUNTER, [(x+6, y-4, (255,255,255))]))
    key("tab")
    key("ret")
    check("Tab wraps to Resume and Enter restores the counter",
          snapshot(COUNTER, [(x-154, y-4, (255,255,255)), (x-140, y+40, green)]))
    key("f2")
    finish(0)
    # Keep physical input out of the pause/resume sequence and observe
    # the disabled frame before releasing the script to resume.
    clients = start_clients(b" --control 1 'slopui inspect; echo barrier=$$; slopbox kill -19 $$; "
                            b"slopui click counter/main/pause && echo barrier=$$; slopbox kill -19 $$; "
                            b"slopui click counter/main/pause && echo focus-resumed' counter", 1)
    script = script_barrier(clients)
    key("shift", "tab")
    check("Shift+Tab outlines Increment in its dark foreground colour",
          snapshot(COUNTER, [(x-154, y+40, (11, 22, 43)), (x-140, y+40, blue)]))
    console.type(b"slopbox kill -18 " + script + b"\n")
    check("scripted pause disables the selected Increment",
          script_barrier(clients) == script and
          snapshot(COUNTER, [(x-154, y+40, (100, 116, 139)), (x-140, y+40, (100, 116, 139))]))
    console.type(b"slopbox kill -18 " + script + b"\n")
    check("scripted resume leaves all buttons unselected",
          console.wait_for(b"focus-resumed", 5) and
          snapshot(COUNTER, [(x-154, y+40, blue), (x-140, y+40, blue),
                             (x+6, y-4, tool), (x-154, y-4, tool)]))
    key("f2")
    finish(0)
    start_clients(b" --control 1 'slopui wait counter/main/increment --enabled && "
                  b"slopui press counter/main/increment && "
                  b"slopui wait counter/main/value --equals 1 && echo ui-ok; "
                  b"slopui press counter/main/increment --generation 1; echo stale=$?'")
    check("slopsh waits and presses by stable ID on the rear counter",
          console.wait_for(b"ui-ok", 6) and
          snapshot(COUNTER, [(x-270, y-24, green), (x-10, y+128, blue),
                             (x-34, y-2, (255, 255, 255))]))
    check("an old generation is stale and returns failure",
          console.wait_for(b"slopui: stale", 3) and console.wait_for(b"stale=1", 3))
    key("alt", "f4")
    check("the updated rear counter survives closing the focused sibling",
          snapshot(COUNTER, [(x-270, y-24, green), (x-10, y+128, (11, 22, 43))]))
    key("f2")
    finish(0)
    pad = start_clients(b" --control 1 'slopsh /etc/slop/pad.sl' pad", 1)[0]
    check("SlopPad script writes a Polish line and reads its number",
          console.wait_for("note=1:Łódź".encode(), 5) and
          snapshot(COUNTER, [(x-96, y-38, green)]))
    key("ret")
    key("a")
    check("SlopPad moves the caret to the typed second line",
          snapshot(COUNTER, [(x-132, y-20, green)]))
    def save_keys(down):
        names = ("ctrl", "s") if down else ("s", "ctrl")
        qmp.command("input-send-event", {"events": [
            {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": name}}}
            for name in names]})

    save_keys(True)
    time.sleep(1.4)
    save_keys(False)
    check("SlopPad reports a saved copy",
          snapshot(COUNTER, [(x-168, y+93, (255,255,255))]))
    # Some emulated keyboards do not generate typematic events.
    key("ctrl", "s")
    key("b")
    check("SlopPad accepts an edit after holding Ctrl+S",
          snapshot(COUNTER, [(x-120, y-20, green)]))
    key("ctrl", "s")
    check("SlopPad saves the edit",
          snapshot(COUNTER, [(x-168, y+93, (255,255,255))]))
    key("f2")
    finish(0)
    console.type(b"cat /tmp/pad-" + pad + b"-1.txt\n")
    check("SlopPad saved both lines as UTF-8",
          console.wait_for("Łódź\r\na\r\n".encode(), 4))
    console.type(b"cat /tmp/pad-" + pad + b"-2.txt\n")
    check("SlopPad reserved the second filename for the edit",
          console.wait_for("Łódź\r\nab\r\n".encode(), 4))
    start_clients(b" --control 1 'slopsh /etc/slop/files.sl' files", 1)
    check("SlopFiles selects the PNG and clicks Up by stable ID",
          console.wait_for(b"selected=alpha.png", 5) and
          console.wait_for(b"parent=/etc\r", 4) and console.wait_for(b"files-ready", 4))
    key("ret")
    key("home")
    check("SlopFiles Enter opens the selected folder and highlights the first row",
          snapshot(COUNTER, [(x-172, y-32, (8,127,133)), (x-172, y-10, (11,22,43))]))
    key("down")
    check("SlopFiles Down moves the selection",
          snapshot(COUNTER, [(x-172, y-10, (8,127,133)), (x-172, y-32, (11,22,43))]))
    # send-key holds keys for 20 ms. Emit both edges explicitly so the
    # second press is distinct even when the first frame arrives sooner.
    def parent_key():
        qmp.command("input-send-event", {"events": [
            {"type": "key", "data": {"down": down,
                                     "key": {"type": "qcode", "data": "backspace"}}}
            for down in (True, False)]})

    parent_key()
    check("SlopFiles first Backspace returns to /etc with Up still enabled",
          snapshot(COUNTER, [(x-172, y-32, (8,127,133)), (x-170, y-67, (52,73,104))]))
    parent_key()
    check("SlopFiles disables Up at root",
          snapshot(OUT / "logs" / f"gfx-files-root-{STAMP}.ppm",
                   [(x-170, y-67, (100,116,139))]))
    key("f2")
    finish(0)
    start_clients(b" --observe 1 'slopui inspect; slopui set files/main/path /etc; "
                  b"echo denied=$?; echo here=$(slopui get files/main/path)' files", 1)
    check("SlopFiles read-only inspection rejects navigation",
          console.wait_for(b"files/main/up role=button enabled=0", 5) and
          console.wait_for(b"denied=1", 3) and console.wait_for(b"here=/", 3))
    key("f2")
    finish(0)
    start_clients(b" --control 1 'slopsh /etc/slop/fields.sl' fields", 1)
    check("script writes and reads Polish text in both fields without moving focus",
          console.wait_for("second=Miasto: Łódź".encode(), 6) and
          snapshot(COUNTER, [(x-106, y-34, green), (x-162, y-42, green)]))
    key("ctrl", "a")
    key("ctrl", "x")
    check("cut removes the selected first line",
          snapshot(COUNTER, [(x-154, y-34, green)]))
    key("tab")
    key("ctrl", "a")
    key("ctrl", "v")
    check("paste replaces the second line with four Polish cells",
          snapshot(COUNTER, [(x-106, y+28, green), (x-162, y+20, green)]))
    key("shift", "left")
    check("Shift+Left selects the last cell",
          snapshot(COUNTER, [(x-118, y+28, green), (x-108, y+43, (36,84,160))]))
    key("a")
    check("typing replaces selection", snapshot(COUNTER, [(x-106, y+28, green)]))
    key("f2")
    finish(0)
    start_clients(b" fields fields")
    key("ctrl", "v")
    check("new desktop starts with an empty clipboard",
          snapshot(COUNTER, [(x-24, y+58, green)]))
    key("a")
    key("alt_r", "l")
    key("ctrl", "a")
    key("ctrl", "x")
    check("cut clears the focused source window",
          snapshot(COUNTER, [(x-24, y+58, green)]))
    key("alt", "f4")
    check("closing source exposes destination",
          snapshot(COUNTER, [(x-284, y-94, green), (x-24, y+58, (11,22,43))]))
    key("ctrl", "v")
    check("desktop clipboard pastes two cells after source closes",
          snapshot(COUNTER, [(x-260, y-94, green)]))
    key("f2")
    finish(0)
    start_clients(b" --observe 1 'slopui inspect; slopui set fields/main/first oops; "
                  b"echo write=$?' fields", 1)
    check("read-only Text Fields grant rejects writes",
          console.wait_for(b"fields/main/second role=text generation=1 actions=none", 5) and
          console.wait_for(b"slopui: denied", 3) and console.wait_for(b"write=1", 3))
    key("f2")
    finish(0)
    start_clients(b" --control 1 'slopsh /etc/slop/counter.sl' counter", 1)
    check("file script pauses, changes language and reads translated button",
          console.wait_for(b"translated=+ Dodaj", 5))
    check("script resumes, clicks three times and reads the committed value",
          console.wait_for(b"result=3", 5) and snapshot(COUNTER, [(x-140, y+40, green)]))
    key("f2")
    finish(0)
    start_clients(b" --observe 2 'slopui inspect; slopui click counter/main/pause; "
                  b"echo pause-denied=$?; slopui press counter/main/increment; "
                  b"echo denied=$?; slopui wait counter/main/value --equals 8 --timeout-ms 50; "
                  b"echo timeout=$?'")
    check("read-only grant exposes roles but denies invocation",
          console.wait_for(b"counter/main/increment role=button enabled=1", 5) and
          console.wait_for(b"counter/main/pause role=button enabled=1", 3) and
          console.wait_for(b"counter/main/language role=button enabled=1", 3) and
          console.wait_for(b"counter/main/value role=value value=0", 3) and
          console.wait_for(b"pause-denied=1", 3) and
          console.wait_for(b"slopui: denied", 3) and console.wait_for(b"denied=1", 3))
    check("unmet wait times out without mutating either counter",
          console.wait_for(b"slopui: timeout", 3) and console.wait_for(b"timeout=1", 3) and
          snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, blue)]))
    key("f2")
    finish(0)
    start_clients(b" --control 1 'slopui wait counter/main/increment --disabled; "
                  b"slopui inspect; slopui press counter/main/increment; echo paused=$?; "
                  b"slopui wait counter/main/increment --enabled && "
                  b"slopui press counter/main/increment && echo translated-ok' counter", 1)
    check("script target is ready for local changes",
          snapshot(COUNTER, [(x-140, y+40, blue)]))
    move(90, -4)
    button(True)
    button(False)
    move(-90, 0)
    move(-90, 0)
    button(True)
    button(False)
    check("translated disabled control retains its stable ID and refuses press",
          console.wait_for(b"counter/main/increment role=button enabled=0", 4) and
          console.wait_for(b'label="+ Dodaj"', 3) and
          console.wait_for(b"slopui: disabled", 3) and console.wait_for(b"paused=1", 3))
    button(True)
    button(False)
    check("resume wakes wait and invokes the translated control",
          console.wait_for(b"translated-ok", 4) and
          snapshot(COUNTER, [(x-140, y+40, green)]))
    key("f2")
    finish(0)
    start_clients(b" --control 1 'slopui inspect; slopui wait counter/main/value "
                  b"--equals 5 --timeout-ms 10000; slopui press counter/main/increment; "
                  b"echo revoked=$?'")
    check("revocable script sees the initial counter",
          console.wait_for(b"counter/main/value role=value value=0", 4) and
          snapshot(COUNTER, [(4, 4, (125, 64, 23))]))
    key("f8")
    check("F8 revokes the waiting script and denies further actions",
          console.wait_for(b"revoked=1", 4) and
          snapshot(COUNTER, [(4, 4, (25, 38, 64)), (x-270, y-24, blue), (x-10, y+128, blue)]))
    key("f2")
    finish(0)

    # Keep the original script alive across a normal close and relaunch.
    clients = start_clients(
        b" --control 1 'slopui inspect && echo barrier=$$; slopbox kill -19 $$; "
        b"slopui inspect; echo readback=$?; slopui press counter/main/increment; "
        b"echo reused=$?' counter", 1)
    script = script_barrier(clients)
    check("script controls slot one before replacement",
          snapshot(COUNTER, [(4, 4, (125, 64, 23)), (x-140, y+40, blue)]))
    key("alt", "f4")
    check("closing the target clears the grant and removes the counter",
          snapshot(COUNTER, [(4, 4, (25, 38, 64)), (x-140, y+40, (11, 22, 43))]))
    key("f1")
    check("launcher is ready to reuse slot one",
          snapshot(COUNTER, [(8, 80, (8, 127, 133))]))
    key("ret")
    check("new counter opens in the script's former slot",
          snapshot(COUNTER, [(126, 33, (118, 235, 206)), (*first, blue)]))
    console.type(b"slopbox kill -18 " + script + b"\n")
    check("the old script cannot inspect or press the replacement counter",
          console.wait_for(b"readback=1", 4) and console.wait_for(b"reused=1", 4) and
          snapshot(COUNTER, [(126, 33, (118, 235, 206)), (*first, blue)]))
    key("f2")
    finish(0)
    # Stop the script itself at a barrier after the first snapshot. The
    # serial shell can then stall the client before releasing the script.
    clients = start_clients(b" --control 1 'slopui inspect; echo barrier=$$; "
                            b"slopbox kill -19 $$; slopui press counter/main/increment "
                            b"--timeout-ms 150; echo late=$?; slopui wait counter/main/value "
                            b"--equals 1 && echo recovered' counter", 1)
    script = script_barrier(clients)
    console.type(b"slopbox kill -19 " + clients[0] + b" && slopbox kill -18 " + script + b"\n")
    check("press dispatched to stopped client reports unknown outcome",
          console.wait_for(b"slopui: outcome unknown", 4) and console.wait_for(b"late=1", 3))
    console.type(b"slopbox kill -18 " + clients[0] + b"\n")
    key("ret")
    check("expired press is not replayed on resume; physical Enter increments once",
          console.wait_for(b"recovered", 4) and snapshot(COUNTER, [(x-140, y+40, green)]))
    key("f2")
    finish(0)
    start_clients(b" --kms")
    check("KMS desktop receives a real flip event and displays both clients",
          console.wait_for(b"slopgfx: KMS flip event received", 4) and
          snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, blue)]))
    key("ret")
    check("KMS replacement frame includes updated content",
          snapshot(COUNTER, [(x-10, y+128, green)]))
    move(-80, -45)
    check("KMS cursor move keeps the prior update on the other page",
          snapshot(COUNTER, [(x-80, y-45, (2, 8, 23)), (x-10, y+128, green)]))
    move(80, 45)
    button(True)
    move(-100, -60)
    button(False)
    check("KMS drag exposes the old footprint and moves the cursor",
          snapshot(COUNTER, [(x-146, y-74, purple), (x-100, y-60, (2, 8, 23)),
                             (x+286, y+100, (11, 22, 43))]))
    key("f2")
    finish(0)
    pid = start(b" --kms")
    check("KMS can be reacquired after restoring the original framebuffer",
          console.wait_for(b"slopgfx: KMS flip event received", 4))
    console.type(b"slopbox kill -KILL " + pid + b"\n")
    finish(137)
    start_clients()
    check("fbdev still displays clients after a killed KMS renderer",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, blue)]))
    key("f2")
    finish(0)
    # Keep DRM master in the serial shell so the renderer's first flip
    # is refused. No device or kernel configuration changes are needed.
    console.type(b"exec 8</dev/dri/card0; echo held=$?\n")
    check("hold DRM master for the fallback case", console.wait_for(b"held=0", 3))
    mark = console.seen
    start_clients(b" --kms")
    check("busy DRM master reports unsynchronised fallback and renders both clients",
          snapshot(COUNTER, [(x-270, y-24, blue), (x-10, y+128, blue)]) and
          (b"fallback fbdev (unsynchronised)" in console.output[mark:] or
           console.wait_for(b"fallback fbdev (unsynchronised)", 3)))
    key("f2")
    finish(0)
    console.type(b"exec 8<&-; echo released=$?\n")
    check("release DRM master before the next session", console.wait_for(b"released=0", 3))
    pid = start()
    console.type(b"slopbox kill -KILL " + pid + b"\n")
    finish(137)
    start()
    console.type(b"slopbox kill -20 $!\n")
    finish(148)
    for session, launch in (("desktop", start), ("viewer", start_viewer)):
        launch()
        key("f2")
        finish(0, f"{session} F2")
        console.type(b"cat /sys/class/tty/tty0/active\n")
        check(f"{session} F2 stays on tty1", console.wait_for(b"tty1", 4))


def run(make):
    global console_output, booted, run_seconds
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    LOG.parent.mkdir(parents=True, exist_ok=True)
    for path in (QMP_SOCKET, SCREENSHOT):
        try:
            path.unlink()
        except FileNotFoundError:
            pass
    environment = os.environ.copy()
    environment["QEMU_QMP"] = str(QMP_SOCKET)
    started = time.monotonic()
    try:
        # --output-sync=none: under `make -j -Otarget` the nested make would otherwise hold
        # back the whole console until the guest has ended (D-189).
        process = subprocess.Popen(
            [make, "--no-print-directory", "--output-sync=none", RUN_TARGET, "QEMU_DISPLAY=none",
             f"KERNEL={KERNEL}", f"BUILD={BUILD}"],
            cwd=ROOT, env=environment, start_new_session=True,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make {RUN_TARGET}: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    qmp = None
    try:
        console.wait_for(b"(Ctrl-A X quits QEMU)", 60)
        booted = booted_image(console.output)
        check(f"make {RUN_TARGET} boots the requested image {INITRAMFS} "
              f"(got {booted})", same_file(booted, INITRAMFS))
        check("the serial shell prompt appears", console.wait_for(PROMPT, 60))
        if failures:
            return 1

        # "crw" is the ls mode prefix and is absent from the echoed command line,
        # so this cannot pass on the echo alone (PR #148 review).
        start = len(console.output)
        console.type(b"ls -l /dev/fb0 /dev/dri/card0; printf 'DEV-END\\n'\n")
        check("ls -l finds the framebuffer and DRM devices",
              console.wait_for(b"DEV-END\r\n", 10) and
              console.output[start:console.seen].count(b"crw") >= 2)

        console.type(b"slopgfx info\n")
        check("slopgfx info finds the framebuffer",
              console.wait_for(b"slopgfx: ", 10))
        match = re.search(rb"slopgfx: (\d+)x(\d+), 32 bpp, stride (\d+)",
                          console.output[console.seen - 200:])
        check("slopgfx info reports a 32-bit framebuffer",
              match is not None and int(match.group(1)) > 0 and
              int(match.group(2)) > 0)

        console.type(b"slopgfx clear ff0000 --hold 3\n")
        check("slopgfx clear paints and holds the framebuffer",
              console.wait_for(b"slopgfx: cleared", 10))
        qmp = QMP(QMP_SOCKET, time.monotonic() + 30)
        time.sleep(1.0)
        qmp.screendump(SCREENSHOT)
        time.sleep(0.3)
        ok, width, height, red = ppm_red(SCREENSHOT)
        check("the QMP screenshot is a valid PPM of the framebuffer size",
              ok and width > 0 and height > 0)
        check("slopgfx clear painted the visible framebuffer red", red)
        if not red:
            print(f"gfx-test: screenshot: {SCREENSHOT}", file=sys.stderr)
        check("slopgfx clear restores the text console", console.wait_for(PROMPT, 10))
        console.type(b"slopgfx mode\n")
        check("the VT is back in text mode after slopgfx",
              console.wait_for(b"slopgfx: mode text", 10))

        console.type(b"slopgfx image /etc/slop/test.ppm --hold 2\n")
        check("slopgfx image loads the PPM fixture",
              console.wait_for(b"slopgfx: image", 10))
        image_x, image_y = (width - 4) // 2, (height - 2) // 2
        check("the centered PPM draws red, green and second-row yellow together",
              capture_frame(qmp, IMAGE_SCREENSHOT, [
                  (image_x, image_y, (255, 0, 0)),
                  (image_x + 1, image_y, (0, 255, 0)),
                  (image_x, image_y + 1, (255, 255, 0))],
                  min(console.deadline, time.monotonic()+2)))
        screen_ok, screen_width, screen_height, _ = ppm_pixels(IMAGE_SCREENSHOT)
        check("the PPM fixture screenshot has the framebuffer size",
              screen_ok and (screen_width, screen_height) == (width, height))
        check("slopgfx image restores the text console",
              console.wait_for(PROMPT, 10))
        console.type(b"slopgfx mode\n")
        check("the VT is back in text mode after slopgfx image",
              console.wait_for(b"slopgfx: mode text", 10))

        for options in (b"--fit --scale 2", b"--scale 0", b"--scale 17", b"--scale --hold 0"):
            console.type(b"slopgfx image /etc/slop/test.ppm " + options + b"; echo invalid=$?\n")
            check(f"image rejects {options.decode()}", console.wait_for(b"invalid=2", 5))
        console.type(b"slopgfx image /etc/slop/test.ppm --scale 3\n")
        check("integer image zoom centres a 12x6 rectangle",
              console.wait_for(f"slopgfx: image 12x6 at {(screen_width-12)//2},"
                               f"{(screen_height-6)//2}".encode(), 5))
        console.type(b"slopgfx image /etc/slop/test.ppm --hold 2 --fit\n")
        fit_h = screen_width // 2
        top = (screen_height-fit_h)//2
        check("fit reports the centred 2:1 image",
              console.wait_for(f"slopgfx: image {screen_width}x{fit_h} at 0,{top}".encode(), 5))
        check("fit preserves black bars, colour boundaries and the second row",
              capture_frame(qmp, FIT_SCREENSHOT, [
                  (0, top-1, (0, 0, 0)),
                  (screen_width//4-1, top, (255, 0, 0)),
                  (screen_width//4, top, (0, 255, 0)),
                  (0, top+fit_h-1, (255, 255, 0)),
                  (0, top+fit_h, (0, 0, 0))], min(console.deadline, time.monotonic()+2)))
        console.type(b"slopgfx mode\n")
        check("fit releases the VT", console.wait_for(b"slopgfx: mode text", 10))
        console.type(b"slopgfx image /etc/slop/alpha.bmp --background abc; echo bad-bg=$?\n")
        check("image rejects a short background colour", console.wait_for(b"bad-bg=2", 5))
        console.type(b"slopgfx image /etc/slop/alpha.bmp --scale 16 --background 0000ff --hold 2\n")
        left, top = (screen_width-48)//2, (screen_height-16)//2
        check("BMP zoom reports the centred 48x16 rectangle",
              console.wait_for(f"slopgfx: image 48x16 at {left},{top}".encode(), 5))
        check("BMP alpha blends over blue and matches the surrounding background",
              capture_frame(qmp, BMP_SCREENSHOT, [(left+dx, top+8, rgb) for dx, rgb in (
                  (-1, (0, 0, 255)), (15, (255, 0, 0)), (16, (0, 128, 127)),
                  (31, (0, 128, 127)), (32, (0, 0, 255)), (48, (0, 0, 255)))],
                  min(console.deadline, time.monotonic()+2)))
        console.type(b"slopgfx mode\n")
        check("BMP releases the VT", console.wait_for(b"slopgfx: mode text", 10))

        # PR #154 review: an option in TEXT's place was drawn as the text.
        console.type(b"slopgfx text --hold 2\n")
        check("slopgfx text refuses an option where TEXT belongs",
              console.wait_for(b"TEXT must come before the options", 10))
        check("the refused slopgfx text returns to the prompt",
              console.wait_for(PROMPT, 10))
        console.type(b"slopgfx text -- --x\n")
        check("slopgfx text draws text that starts with -- after --",
              console.wait_for(b"slopgfx: text 17x7 at ", 10))
        check("slopgfx text without a hold returns to the prompt",
              console.wait_for(PROMPT, 10))

        console.type(b'slopgfx text "SLOP GFX" --scale 2 --color 00ff00 '
                     b'--hold 2\n')
        check("slopgfx text draws the string",
              console.wait_for(b"slopgfx: text ", 10) and
              console.wait_for(b"\n", 1))
        # The last one: the line of the command before can be close to it.
        text_results = list(re.finditer(
            rb"slopgfx: text (\d+)x(\d+) at (\d+),(\d+)",
            console.output[:console.seen]))
        text_ok = bool(text_results)
        text_result = text_results[-1] if text_ok else None
        text_width, text_height, text_x, text_y = (
            tuple(int(value) for value in text_result.groups())
            if text_ok else (0, 0, 0, 0))
        # The box is the inked area: 7 advances of 12 plus one 10-pixel glyph
        # wide, one 14-pixel glyph high (no trailing gap column or blank row).
        check("slopgfx text reports a 94x14 box centered on the screen",
              text_ok and (text_width, text_height) == (94, 14) and
              text_x == (screen_width - text_width) // 2 and
              text_y == (screen_height - text_height) // 2)
        # Scale 2: S starts .####; G and X are the sixth and eighth cells.
        green, black = (0, 255, 0), (0, 0, 0)
        check("one frame shows the S, G and X in green with black edges",
              capture_frame(qmp, TEXT_SCREENSHOT, [
                  (text_x, text_y, black),
                  (text_x + 2, text_y, green),
                  (text_x + 5 * 12 + 2, text_y, green),
                  (text_x + 7 * 12, text_y, green),
                  (text_x + text_width - 1, text_y, green),
                  (text_x + text_width, text_y, black)],
                  min(console.deadline, time.monotonic()+2)))
        check("the text screenshot has the framebuffer size",
              ppm_pixels(TEXT_SCREENSHOT)[:3] == (True, width, height))
        check("slopgfx text restores the text console",
              console.wait_for(PROMPT, 10))
        console.type(b"slopgfx mode\n")
        check("the VT is back in text mode after slopgfx text",
              console.wait_for(b"slopgfx: mode text", 10))

        # PR #148 review: the SIGINT/SIGTERM restoration must have a regression test.
        console.type(b"slopgfx clear 00ff00 --hold 30 &\n")
        check("the background slopgfx starts holding the screen",
              console.wait_for(b"slopgfx: cleared", 10))
        console.type(b"slopgfx mode\n")
        check("the background slopgfx is in graphics mode",
              console.wait_for(b"slopgfx: mode graphics", 10))
        # Issue #150: wait for the job to exit instead of sleeping a fixed time,
        # so a slow runner cannot read the mode before SIGINT is handled, and
        # check the status before the mode so no wait skips past the other's
        # output. slopgfx restores KD_TEXT before it exits, so the mode is
        # still "graphics" here if the restoration is missing.
        console.type(b"slopbox kill -INT $!; wait $!; echo hold-status=$?\n")
        check("the interrupted hold exits with status 130",
              console.wait_for(b"hold-status=130", 10))
        console.type(b"slopgfx mode\n")
        check("SIGINT restores text mode before slopgfx exits",
              console.wait_for(b"slopgfx: mode text", 10))

        desktop_test(console, qmp, screen_width, screen_height)
        console.type(b"slopgfx bench; echo interrupted=$?; slopgfx mode\n")
        check("benchmark starts drag", console.wait_for(b"bench: starting drag", 8))
        qmp.command("send-key", {"keys": [{"type": "qcode", "data": "esc"}]})
        check("Esc interrupts benchmark with failure and restores text",
              console.wait_for(b"interrupted=1", 4) and console.wait_for(b"slopgfx: mode text", 3))
        console.type(b"slopgfx bench; echo bench-status=$?; slopgfx mode\n")
        check("eight-window benchmark reports 600 synthetic drag frames",
              console.wait_for(b"windows=8 frames=600", 40))
        check("benchmark records CPU, copied pixels, deadlines and distributions",
              all(console.wait_for(field, 3) for field in
                  (b"cpu_us=", b"copied_pixels=", b"late=", b"compose_us p50=",
                   b"p95=", b"p99=", b"input_to_copy_us p50=", b"p95=", b"p99=")))
        check("benchmark exits successfully and restores text",
              console.wait_for(b"bench-status=0", 3) and console.wait_for(b"slopgfx: mode text", 3))
        console.type(b"slopgfx bench --kms; echo kms-status=$?; slopgfx mode\n")
        check("KMS benchmark measures matching events separately from copies",
              console.wait_for(b"bench: kms ", 40) and
              console.wait_for(b"input_to_event_us p50=", 3) and
              console.wait_for(b"p95=", 3) and console.wait_for(b"p99=", 3))
        check("KMS benchmark exits successfully and restores text",
              console.wait_for(b"kms-status=0", 40) and console.wait_for(b"slopgfx: mode text", 3))
        supervisor_death(console, qmp, screen_width, screen_height)
        console.type(b"slopctl poweroff\n")
        check("slopctl poweroff powers the VM down",
              console.wait_for(b"reboot: Power down", 30))
        console.read(max(0.0, console.deadline - time.monotonic()))
        try:
            status = process.wait(timeout=max(1.0, console.deadline -
                                              time.monotonic()))
        except subprocess.TimeoutExpired:
            status = None
        check("QEMU exits cleanly", status == 0)
        check("no kernel panic", b"Kernel panic" not in console.output)
    except OSError as error:
        check(f"console or QMP I/O failed: {error}", False)
    finally:
        if qmp is not None:
            qmp.close()
        if process.returncode is None:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()
        process.stdout.close()
        try:
            process.stdin.close()
        except BrokenPipeError:
            pass
        run_seconds = time.monotonic() - started
        LOG.write_bytes(console.output)
        console_output = console.output
        try:
            QMP_SOCKET.unlink()
        except FileNotFoundError:
            pass
        shutil.rmtree(QMP_DIR, ignore_errors=True)
    return 0 if failures == 0 else 1


def main():
    test_delayed_frame()
    result = run(sys.argv[1] if len(sys.argv) > 1 else "make")
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    accel = accelerator(console_output).split()[0]
    timing = ""
    if run_seconds is not None:
        timing = (f"qemu-timing: accel={accel} duration={run_seconds:.2f}s "
                  f"deadline={TIMEOUT:g}s {LABEL}, whole run\n")
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(
        f"test: {LABEL}\n"
        f"when: {STAMP}\n"
        f"kernel: {KERNEL}\n"
        f"kernel version: {kernel_version}\n"
        f"initramfs requested: {INITRAMFS}\n"
        f"initramfs booted: {booted or 'unknown (no run: booting line)'}\n"
        f"run target: make {RUN_TARGET}\n"
        f"accelerator: {accelerator(console_output)}\n"
        f"timeout: {TIMEOUT:g}s\n"
        + timing +
        "checks: /dev/fb0 and /dev/dri/card0 exist, slopgfx info, red framebuffer "
        "screenshot, PPM image fixture and its pixels, centered text screenshot "
        "and its glyph pixels, clean poweroff\n"
        f"result: {'PASS' if result == 0 else 'FAIL'}\n"
        f"log: {LOG}\n"
        f"screenshot: {SCREENSHOT}\n"
        f"image screenshot: {IMAGE_SCREENSHOT}\n"
        f"fitted image screenshot: {FIT_SCREENSHOT}\n"
        f"BMP screenshot: {BMP_SCREENSHOT}\n"
        f"text screenshot: {TEXT_SCREENSHOT}\n"
        f"screenshots of failed checks: {kept_frames} "
        f"({OUT / 'logs'}/gfx-failed-{STAMP}-*.ppm)\n")
    print(timing, end="")
    if result == 0:
        print(f"QEMU boot (framebuffer): PASS ({checks} checks); report: {REPORT}")
    else:
        print(f"QEMU boot (framebuffer): FAIL ({failures} of {checks} checks); "
              f"report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
