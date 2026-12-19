"""X11 core protocol experiment: one little-endian client, one window."""
import socket
from struct import pack, unpack
import sys

from window import H, W, Window, read, require

ROOT, COLORMAP, VISUAL = 1, 2, 3
BASE, MASK = 0x200000, 0x1fffff
EVENTS = (1 << 15) | (1 << 2) | (1 << 3)
ATOMS = {b"WM_PROTOCOLS": 69, b"WM_DELETE_WINDOW": 70}


def setup(sock):
    order, _, major, minor, name, auth, _ = unpack("<BB5H", read(sock, 12))
    require((order, major, minor, name, auth) == (108, 11, 0, 0, 0))
    info = pack("<4I2H8B4x", 1, BASE, MASK, 0, 4, 65535, 1, 1, 0, 0, 32, 32, 8, 255)
    fmt = pack("<BBB5x", 24, 32, 32)
    screen = pack("<5I6HIBBBB", ROOT, COLORMAP, 0xffffff, 0, 0,
                  W, H, 94, 48, 1, 1, VISUAL, 0, 0, 24, 1)
    depth = pack("<BxH4x", 24, 1)
    visual = pack("<IBBHIII4x", VISUAL, 4, 8, 256, 0xff0000, 0xff00, 0xff)
    body = info+b"Slop"+fmt+screen+depth+visual
    sock.sendall(pack("<BBHHH", 1, 0, 11, 0, len(body)//4)+body)


def resource(value):
    return value & ~MASK == BASE


def serve(sock, window):
    setup(sock)
    win = gc = None
    mapped = delete = False
    seq = 0
    while True:
        op, detail, units = unpack("<BBH", read(sock, 4))
        require(units > 0)
        body = read(sock, 4*units-4)
        seq = (seq+1) & 65535
        if op == 1:  # CreateWindow, one event-mask attribute
            i, parent, x, y, w, h, border, kind, visual, mask, events = unpack("<IIhhHHHHIII", body)
            require(win is None and resource(i) and parent == ROOT and detail == 24
                    and (x, y, w, h, border, kind) == (0, 0, W, H, 0, 1)
                    and visual == VISUAL and mask == 2048 and events == EVENTS)
            win = i
        elif op == 55:  # CreateGC
            i, drawable, mask = unpack("<III", body)
            require(win == drawable and not mask and gc is None and i != win and resource(i))
            gc = i
        elif op == 16:  # InternAtom
            length, = unpack("<H2x", body[:4])
            atom = body[4:4+length]
            require(detail <= 1 and len(body) == 4+((length+3) & ~3) and atom in ATOMS)
            sock.sendall(pack("<BxHII20x", 1, seq, 0, ATOMS[atom]))
        elif op == 18:  # ChangeProperty
            require(detail == 0 and unpack("<IIIB3xII", body) == (win, 69, 4, 32, 1, 70))
            delete = True
        elif op == 8:  # MapWindow
            require(not mapped and unpack("<I", body) == (win,))
            mapped = True
            sock.sendall(pack("<BxHI5H14x", 12, seq, win, 0, 0, W, H, 0))
        elif op == 72:  # PutImage (ZPixmap)
            drawable, context, w, h, x, y, pad, depth = unpack("<IIHHhhBB2x", body[:20])
            require(mapped and drawable == win and context == gc and detail == 2
                    and not pad and depth == 24)
            px, py = window.present((x, y, w, h), body[20:])
            for kind in (4, 5):
                sock.sendall(pack("<BBH4I4hHBx", kind, 1, seq, seq, ROOT, win, 0,
                                  px, py, px, py, 256 if kind == 5 else 0, 1))
            if delete:
                # The lab requests a graceful close after the first upload.
                sock.sendall(pack("<BBHIII16x", 33, 32, seq, win, 69, 70))
                delete = False
        elif op == 4:  # DestroyWindow
            require(unpack("<I", body) == (win,))
            return
        else:
            raise ValueError("unsupported X11 request")


if __name__ == "__main__":
    import struct
    try:
        client = socket.socket(fileno=int(sys.argv[1]))
        client.settimeout(4)
        serve(client, Window(int(sys.argv[2])))
    except (OSError, EOFError, ValueError, struct.error):
        sys.exit(1)
