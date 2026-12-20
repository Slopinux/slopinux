"""QEMU guestfwd command: one fresh TCP stream per TLS exchange."""
import os
import select
import socket
import sys

with socket.create_connection(("127.0.0.1", int(sys.argv[1])), timeout=10) as sock:
    while True:
        ready, _, _ = select.select([0, sock], [], [], 15)
        if not ready:
            break
        if 0 in ready:
            data = os.read(0, 16384)
            if not data:
                break
            sock.sendall(data)
        if sock in ready:
            data = sock.recv(16384)
            if not data:
                break
            sys.stdout.buffer.write(data)
            sys.stdout.buffer.flush()
