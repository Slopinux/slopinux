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
        self.image = bytearray(W*H*4)

    def present(self, rect, pixels):
        x, y, w, h = rect
        require(0 <= x < x+w <= W and 0 <= y < y+h <= H and len(pixels) == w*h*4)
        for i in range(h):
            start = ((y+i)*W+x)*4
            self.image[start:start+w*4] = pixels[i*w*4:(i+1)*w*4]
        self.sock.sendall(struct.pack("<4I", *rect) + pixels)
        hit = struct.unpack("<II", read(self.sock, 8))
        require(hit[0] < W and hit[1] < H)
        # Test oracle: compare the real compositor output before acknowledging.
        require(read(self.sock, W*H*4) == self.image)
        return hit
