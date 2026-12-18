"""Private host-only display lab. No display device, listeners or network."""
from contextlib import contextmanager
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys

from window import H, W, Window, read, require
from wayland import string, words

HERE = Path(__file__).parent


@contextmanager
def process(*args, **kwargs):
    child = subprocess.Popen(args, **kwargs)
    try:
        yield child
    finally:
        if child.poll() is None:
            child.kill()
        child.wait()


def relay(endpoint, native):
    """Only complete, bounded rectangles cross into the native session."""
    frames = []
    try:
        while True:
            header = read(endpoint, 16)
            x, y, w, h = struct.unpack("<4I", header)
            require(0 <= x < x+w <= W and 0 <= y < y+h <= H)
            pixels = read(endpoint, w*h*4)
            if not frames and (w, h) != (W, H):
                native.sendall(words(0, 0, W, H)+bytes(W*H*4))
                read(native, 8+W*H*4)
            native.sendall(header+pixels)
            result = read(native, 8+W*H*4)
            endpoint.sendall(result[:8])
            require(len(frames) < 8)
            frames.append(((x, y, w, h), result[8:]))
    except EOFError:
        return frames


@contextmanager
def adapter(name, native, expected=()):
    a, b = socket.socketpair()
    front, back = socket.socketpair()
    a.settimeout(4)
    front.settimeout(5)
    with a, b, front, back, ThreadPoolExecutor(1) as pool, process(
            sys.executable, "-B", HERE / (name+".py"), str(b.fileno()), str(back.fileno()),
            pass_fds=(b.fileno(), back.fileno())) as bridge:
        b.close()
        back.close()
        frames = pool.submit(relay, front, native)
        yield a, bridge
        require(frames.result(5) == list(expected))


def send(sock, obj, op, payload=b"", fd=None):
    packet = words(obj, ((8+len(payload)) << 16) | op) + payload
    if fd is None:
        sock.sendall(packet)
    else:
        require(sock.sendmsg([packet], [(socket.SOL_SOCKET, socket.SCM_RIGHTS,
                                         struct.pack("i", fd))]) == len(packet))


def event(sock, obj, op, length):
    require(read(sock, 8) == words(obj, (length+8) << 16 | op))
    return read(sock, length)


def bind_globals(sock):
    send(sock, 1, 1, words(2))
    for i, name in enumerate(("wl_compositor", "wl_shm", "xdg_wm_base", "wl_seat"), 1):
        entry = words(i)+string(name)+words(1)
        require(event(sock, 2, 0, len(entry)) == entry)
        send(sock, 2, 0, entry+words(i+2))
    require(event(sock, 4, 0, 4) == words(1))
    require(event(sock, 6, 0, 4) == words(1))


# Only an intentional protocol rejection is success here. EOF, timeout,
# uncaught exceptions and normal completion must all fail the test.
def invalid_wayland(native):
    for packet in (words(1, 4 << 16), words(98, 8 << 16),
                   words(1, 13 << 16, 2)+b"x", words(1, 1028 << 16)+bytes(1020)):
        with adapter("wayland", native) as (sock, bridge):
            sock.sendall(packet)
            sock.shutdown(socket.SHUT_WR)
            require(bridge.wait(5) == 66)
    with adapter("wayland", native) as (sock, bridge):
        sock.sendall(words(1, 12 << 16, 1))  # duplicate object ID
        require(bridge.wait(5) == 65)
    for case in ("oversize", "outside", "extra fd"):
        with adapter("wayland", native) as (sock, bridge):
            bind_globals(sock)
            size = 4*1024*1024+4 if case == "oversize" else W*H*4
            fd = os.memfd_create("invalid-pool")
            try:
                os.ftruncate(fd, size)
                if case == "extra fd":
                    packet = words(4, 16 << 16, 10, size)
                    require(sock.sendmsg([packet], [(socket.SOL_SOCKET, socket.SCM_RIGHTS,
                                                     struct.pack("ii", fd, fd))]) == len(packet))
                else:
                    send(sock, 4, 0, words(10, size), fd)
            finally:
                os.close(fd)
            if case == "outside":
                send(sock, 10, 0, words(11, 4, W, H, W*4, 1))
            sock.shutdown(socket.SHUT_WR)
            require(bridge.wait(5) == 65)


def wayland(native):
    pixels = b"".join(words(0x123456+y)*W for y in range(H))
    padded = b"".join(words(0x123456+y)*W + words(0xabcdef) for y in range(H))
    with adapter("wayland", native, [((0, 0, W, H), pixels)]) as (sock, bridge):
        bind_globals(sock)
        send(sock, 3, 0, words(7))
        send(sock, 5, 2, words(8, 7))
        send(sock, 8, 1, words(9))
        send(sock, 7, 6)
        require(event(sock, 9, 0, 12) == words(W, H, 0))
        send(sock, 8, 4, event(sock, 8, 0, 4))
        fd = os.memfd_create("test")
        try:
            require(os.write(fd, padded) == len(padded))
            send(sock, 4, 0, words(10, len(padded)), fd)
        finally:
            os.close(fd)
        send(sock, 10, 0, words(11, 0, W, H, W*4+4, 1))
        send(sock, 7, 1, words(11, 0, 0))
        send(sock, 7, 3, words(12))
        send(sock, 7, 6)
        event(sock, 11, 0, 0)
        event(sock, 12, 0, 4)
        require(event(sock, 1, 1, 4) == words(12))
        send(sock, 9, 0)
        send(sock, 8, 0)
        send(sock, 7, 0)
        require(bridge.wait(5) == 0)


def x11(native, client=None):
    expected = bytearray(W*H*4)
    colors = words(0x112233, 0x445566, 0x778899, 0xaabbcc)
    for i in range(2):
        start = ((22+i)*W+16)*4
        expected[start:start+8] = colors[i*8:i*8+8]
    with adapter("x11", native, [((16, 22, 2, 2), expected)]) as (sock, bridge):
        if client:
            with process(client, stdin=sock) as external:
                require(external.wait(5) == 0)
        else:
            xsetup(sock)
            win, gc = 0x200001, 0x200002
            sock.sendall(struct.pack("<BBHIIhhHHHHIII", 1, 24, 9, win, 1, 0, 0, W, H,
                                     0, 1, 3, 2048, 32780))
            sock.sendall(struct.pack("<BBHIII", 55, 0, 4, gc, win, 0))
            sock.sendall(struct.pack("<BBHI", 8, 0, 2, win))
            require(read(sock, 32) == struct.pack("<BxHI5H14x", 12, 3, win, 0, 0, W, H, 0))
            sock.sendall(struct.pack("<BBHIIHHhhBB2x", 72, 2, 10, win, gc, 2, 2,
                                     16, 22, 0, 24)+colors)
            for kind in (4, 5):
                e = read(sock, 32)
                require(e[:2] == bytes([kind, 1]) and e[12:16] == words(win)
                        and e[24:28] == struct.pack("<hh", 17, 23))
            sock.sendall(struct.pack("<BBHI", 4, 0, 2, win))
        require(bridge.wait(5) == 0)


def xsetup(sock):
    sock.sendall(struct.pack("<BB5H", 108, 0, 11, 0, 0, 0, 0))
    require(read(sock, 8) == struct.pack("<BBHHH", 1, 0, 11, 0, 29))
    require(read(sock, 116)[32:36] == b"Slop")


def companion(native):
    a, b = socket.socketpair()
    a.settimeout(4)
    with a, b, ThreadPoolExecutor(1) as pool:
        frames = pool.submit(relay, a, native)
        win = Window(b.detach())
        with win.sock:
            image = bytearray(W*H*4)
            expected = []
            for changes, rect in [
                ([], (0, 0, W, H)),
                ([(0, 0)], (0, 0, 1, 1)),
                ([(W-1, H-1)], (W-1, H-1, 1, 1)),
                ([(17, 23), (20, 21), (16, 24)], (16, 21, 5, 4)),
            ]:
                for x, y in changes:
                    image[4*(y*W+x)] = 255
                require(win.snapshot(image) == (17, 23))
                require(win.snapshot(image) is None)
                expected.append((rect, bytes(image)))
        require(frames.result(5) == expected)


def main():
    a, b = socket.socketpair()
    a.settimeout(5)
    with a, b, process(sys.argv[1], "--window", stdin=b, stdout=b) as desktop:
        b.close()
        if sys.argv[2:3] == ["--x11"]:
            x11(a, sys.argv[3])
            print("gfx-lab: PASS external XCB setup, expose, upload, input and WM_DELETE_WINDOW")
        elif len(sys.argv) > 2:
            initial = struct.pack(f"<{W*H}I", *range(65536, 65536+W*H))
            changed = bytearray(initial)
            for y in range(22, 25):
                start = (W*y+16)*4
                changed[start:start+12] = words(0x987654)*3
            expected = [((0, 0, W, H), initial), ((16, 22, 3, 3), changed)]
            with adapter("wayland", a, expected) as (sock, bridge):
                env = dict(os.environ, WAYLAND_SOCKET=str(sock.fileno()))
                with process(sys.argv[2], env=env, pass_fds=(sock.fileno(),)) as client:
                    require(client.wait(6) == 0 and bridge.wait(5) == 0)
            print("gfx-lab: PASS Linux Wayland client, full frame then 36-byte click damage")
        else:
            invalid_wayland(a)
            wayland(a)
            print("gfx-lab: PASS Wayland configure, shm, frame, release and invalid records")
            for packet in (bytes(4), struct.pack("<BBHI", 8, 0, 2, 0x200001),
                           struct.pack("<BBH", 72, 2, 1)):
                with adapter("x11", a) as (sock, bridge):
                    xsetup(sock)
                    sock.sendall(packet)
                    require(bridge.wait(5) == 1)
            with adapter("x11", a) as (sock, bridge):
                xsetup(sock)
                bridge.kill()
                require(bridge.wait(5) < 0 and desktop.poll() is None)
            x11(a)
            print("gfx-lab: PASS X11 malformed records, bridge death and fresh window")
            companion(a)
            print("gfx-lab: PASS local damage bounds, retained pixels and unchanged snapshots")
        a.sendall(bytes(16))
        require(desktop.wait(5) == 0)


if __name__ == "__main__":
    main()
