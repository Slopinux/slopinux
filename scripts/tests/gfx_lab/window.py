"""Local test transport: one stream, one fixed XRGB window, no handle passing."""
import socket
import struct

W, H = 356, 182


def require(condition):
    if not condition:
        raise ValueError("invalid or unsupported record")


def read(sock, size):
    data = bytearray()
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise EOFError
        data.extend(part)
    return bytes(data)


class Window:
    def __init__(self, fd):
        self.sock = socket.socket(fileno=fd)
        self.sock.settimeout(4)
        self.image = None

    def present(self, rect, pixels):
        x, y, w, h = rect
        require(0 <= x < x+w <= W and 0 <= y < y+h <= H and len(pixels) == w*h*4)
        self.sock.sendall(struct.pack("<4I", *rect) + pixels)
        hit = struct.unpack("<II", read(self.sock, 8))
        require(hit[0] < W and hit[1] < H)
        return hit

    def snapshot(self, pixels):
        """Linux companion for full-frame sources. Keep only the last acked image."""
        require(len(pixels) == W*H*4)
        previous = self.image
        if previous == pixels:
            return None
        if previous is None:
            hit = self.present((0, 0, W, H), pixels)
        else:
            left, top, right, bottom = W, H, 0, 0
            for y in range(H):
                start = y*W*4
                old = previous[start:start+W*4]
                new = pixels[start:start+W*4]
                if old == new:
                    continue
                top, bottom = min(top, y), y+1
                for x in range(left):
                    if old[x*4:x*4+4] != new[x*4:x*4+4]:
                        left = x
                        break
                for x in range(W-1, right-1, -1):
                    if old[x*4:x*4+4] != new[x*4:x*4+4]:
                        right = x+1
                        break
            damage = b"".join(pixels[(y*W+left)*4:(y*W+right)*4] for y in range(top, bottom))
            hit = self.present((left, top, right-left, bottom-top), damage)
        self.image = bytes(pixels)
        return hit
