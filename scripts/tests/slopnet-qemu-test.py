#!/usr/bin/env python3
"""QEMU network test for slopnet (Stage 9 #7, criterion 6).

Starts a TCP server on 127.0.0.1 (an unused port) that answers every connection with
"slopnet-host-ok", then boots the slopnet test image through scripts/run-qemu.sh with
a virtio card on QEMU user networking. The guest reaches the server as 10.0.2.2:PORT;
PORT is passed as slopnet.port=PORT on the kernel command line. QEMU's user network
has no route to anything but the host in these checks, and nothing needs internet.

Environment: BUILD, KERNEL, PYTHON, INITRAMFS, TIMEOUT as for run-qemu.sh; LABEL.
Exit status: run-qemu.sh's, or 1 if the guest never reached the server.
"""

from __future__ import annotations

import os
import socket
import subprocess
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPLY = b"slopnet-host-ok\n"
MAX_CONNECTIONS = 64


class Server:
    def __init__(self) -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(8)
        self.port = self.sock.getsockname()[1]
        self.connections = 0
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self) -> None:
        while self.connections < MAX_CONNECTIONS:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                return
            self.connections += 1
            with conn:
                try:
                    conn.settimeout(5)
                    conn.sendall(REPLY)
                except OSError:
                    pass

    def close(self) -> None:
        self.sock.close()
        self.thread.join(timeout=5)


def main() -> int:
    server = Server()
    env = dict(os.environ)
    env.update({
        "QEMU_NET": "-nic user,model=virtio-net-pci",
        "APPEND_EXTRA": f"slopnet.port={server.port}",
        "BANNER": "slopnet-selftest: PASS",
        "BANNER_PREFIX": "[selftest] ",
        "BANNER_WHOLE": "1",
        "FAIL_PATTERN": "slopnet-selftest: FAIL",
        "EXPECT": "poweroff",
    })
    env.setdefault("LABEL", "QEMU boot (slopnet network)")
    status = subprocess.run(["sh", str(ROOT / "scripts" / "run-qemu.sh"), "test"],
                            env=env).returncode
    server.close()
    if status == 0 and server.connections == 0:
        print(f"{env['LABEL']}: FAIL: the guest never connected to the host server",
              file=sys.stderr)
        return 1
    if status == 0:
        print(f"{env['LABEL']}: host server accepted {server.connections} connections")
    return status


if __name__ == "__main__":
    sys.exit(main())
