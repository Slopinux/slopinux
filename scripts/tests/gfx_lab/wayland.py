"""Single-surface Wayland wire experiment, Linux x86-64 test host only."""
import fcntl
import os
import socket
import struct
import sys
import time

from window import H, W, Window


class Rejected(Exception):
    """An explicit protocol check failed, not an adapter or transport error."""


class BadHeader(Rejected):
    """The object ID or packet length is invalid."""


def require(condition):
    if not condition:
        raise Rejected


GLOBALS = {1: "wl_compositor", 2: "wl_shm", 3: "xdg_wm_base", 4: "wl_seat"}


def words(*values):
    return struct.pack(f"<{len(values)}I", *values)


def string(value):
    raw = value.encode("ascii") + b"\0"
    return words(len(raw)) + raw + bytes(-len(raw) % 4)


class Display:
    def __init__(self, client, window):
        self.client = client
        self.window = window
        self.ids = {1: "wl_display"}
        self.fd = self.pool = None
        self.configured = self.acked = self.entered = False
        self.serial = 0
        self.attached = self.callback = None

    def receive(self, size):
        data = bytearray()
        while len(data) < size:
            chunk, anc, flags, _ = self.client.recvmsg(
                size-len(data), socket.CMSG_SPACE(4), socket.MSG_CMSG_CLOEXEC)
            if not chunk:
                raise EOFError
            require(not flags & socket.MSG_CTRUNC)
            for level, kind, value in anc:
                require(level == socket.SOL_SOCKET and kind == socket.SCM_RIGHTS
                        and len(value) == 4 and self.fd is None)
                self.fd, = struct.unpack("i", value)
            data.extend(chunk)
        return bytes(data)

    def emit(self, obj, op, payload=b""):
        self.client.sendall(words(obj, ((8+len(payload)) << 16) | op) + payload)

    def new(self, obj, name):
        require(1 < obj < 0xff000000 and obj not in self.ids and name not in self.ids.values())
        self.ids[obj] = name

    def find(self, name):
        return next((i for i, n in self.ids.items() if n == name), None)

    def delete(self, obj):
        del self.ids[obj]
        self.emit(1, 1, words(obj))

    def done(self, obj):
        self.emit(obj, 0, words((time.monotonic_ns() // 1000000) & 0xffffffff))
        self.delete(obj)

    def bind(self, body):
        require(len(body) >= 16)
        key, = struct.unpack_from("<I", body)
        name = GLOBALS.get(key)
        require(name and body[:-4] == words(key)+string(name)+words(1))
        obj, = struct.unpack("<I", body[-4:])
        self.new(obj, name)
        if name == "wl_shm":
            self.emit(obj, 0, words(1))  # XRGB8888
        elif name == "wl_seat":
            self.emit(obj, 0, words(1))  # pointer only

    def commit(self, surface):
        role = self.find("xdg_surface")
        top = self.find("xdg_toplevel")
        require(role and top)
        if not self.configured:
            require(not self.attached)
            self.emit(top, 0, words(W, H, 0))
            self.emit(role, 0, words(1))
            self.configured = True
            return
        require(self.acked and self.attached and self.find("wl_buffer") == self.attached)
        data = os.pread(self.pool, self.pitch*H, self.offset)
        require(len(data) == self.pitch*H)
        pixels = b"".join(data[i*self.pitch:i*self.pitch+W*4] for i in range(H))
        hit = self.window.snapshot(pixels)
        self.emit(self.attached, 0)
        self.attached = None
        if self.callback:
            self.done(self.callback)
            self.callback = None
        ptr = self.find("wl_pointer")
        if ptr and hit:
            x, y = hit
            self.serial += 3
            if not self.entered:
                self.emit(ptr, 0, words(self.serial, surface, x*256, y*256))
                self.entered = True
            stamp = (time.monotonic_ns() // 1000000) & 0xffffffff
            for state in (1, 0):
                self.emit(ptr, 3, words(self.serial+2-state, stamp, 272, state))

    def run(self):
        while True:
            obj, header = struct.unpack("<II", self.receive(8))
            size, op = header >> 16, header & 65535
            if obj not in self.ids or not 8 <= size <= 1024 or size % 4:
                raise BadHeader
            body = self.receive(size-8)
            args = struct.unpack(f"<{len(body)//4}I", body)
            match self.ids[obj], op, args:
                case "wl_display", 0, (i,):
                    self.new(i, "sync")
                    self.done(i)
                case "wl_display", 1, (i,):
                    self.new(i, "wl_registry")
                    for key, name in GLOBALS.items():
                        self.emit(i, 0, words(key)+string(name)+words(1))
                case "wl_registry", 0, _:
                    self.bind(body)
                case "wl_compositor", 0, (i,):
                    self.new(i, "wl_surface")
                case "wl_seat", 0, (i,):
                    self.new(i, "wl_pointer")
                case "xdg_wm_base", 2, (i, surface):
                    require(self.find("wl_surface") == surface)
                    self.new(i, "xdg_surface")
                case "xdg_surface", 1, (i,):
                    self.new(i, "xdg_toplevel")
                case "xdg_surface", 4, (1,):
                    require(self.configured and not self.acked)
                    self.acked = True
                case "wl_shm", 0, (i, size):
                    require(self.fd is not None and self.pool is None and 0 < size <= 4*1024*1024)
                    require(os.fstat(self.fd).st_size >= size)
                    # Probe seal support, not immutability: copy with pread and reject short reads.
                    require(fcntl.fcntl(self.fd, fcntl.F_GET_SEALS) >= 0)
                    self.pool, self.fd, self.limit = self.fd, None, size
                    self.new(i, "wl_shm_pool")
                case "wl_shm_pool", 0, (i, off, w, h, pitch, 1):
                    require((w, h) == (W, H) and pitch >= W*4 and not (off | pitch) % 4
                            and off+pitch*h <= self.limit)
                    self.new(i, "wl_buffer")
                    self.offset, self.pitch = off, pitch
                case "wl_shm_pool", 1, ():
                    self.delete(obj)
                case "wl_surface", 1, (buffer, 0, 0):
                    require(self.find("wl_buffer") == buffer and self.acked)
                    self.attached = buffer
                case "wl_surface", 2, (_, _, _, _):
                    pass  # Conservative full damage.
                case "wl_surface", 3, (i,):
                    self.new(i, "frame")
                    self.callback = i
                case "wl_surface", 6, ():
                    self.commit(obj)
                case "wl_buffer", 0, ():
                    require(not self.attached)
                    self.delete(obj)
                case "xdg_toplevel", 0, ():
                    self.delete(obj)
                case "xdg_surface", 0, ():
                    require(not self.find("xdg_toplevel"))
                    self.delete(obj)
                case "wl_surface", 0, ():
                    require(not self.find("xdg_surface") and not self.callback)
                    return
                case _:
                    raise Rejected("unsupported request")


if __name__ == "__main__":
    try:
        sock = socket.socket(fileno=int(sys.argv[1]))
        sock.settimeout(4)
        Display(sock, Window(int(sys.argv[2]))).run()
    except BadHeader:
        sys.exit(66)
    except Rejected:
        sys.exit(65)
    except (OSError, EOFError):
        sys.exit(1)
