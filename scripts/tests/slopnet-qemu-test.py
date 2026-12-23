#!/usr/bin/env python3
"""QEMU network test for slopnet (Stage 9 #7, criterion 6).

Starts a TCP server on 127.0.0.1 (an unused port) that answers every connection with
"slopnet-host-ok" and the scripted DNS server of scripts/dnsserver.py (UDP and
TCP on another port), then boots the slopnet test image through run-qemu.sh
with a virtio card on QEMU user networking. The guest reaches both as 10.0.2.2; the
ports are passed as slopnet.port=PORT and slopnet.dns=PORT on the kernel command
line. Nothing needs internet.

Environment: BUILD, KERNEL, PYTHON, INITRAMFS, TIMEOUT as for run-qemu.sh; LABEL;
RUN_QEMU, the path of run-qemu.sh (default scripts/run-qemu.sh).
Exit status: run-qemu.sh's, or 1 if the guest never reached the TCP server or did not
query the DNS server over both UDP and TCP.
"""

from __future__ import annotations

import os
import socket
import subprocess
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# In slopnet's own repository the shared scripts are in sdk/.
sys.path += [str(ROOT / "sdk"), str(ROOT / "scripts")]
import dnsserver  # noqa: E402  (scripts/dnsserver.py)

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
    dns = dnsserver.DnsServer(("127.0.0.1",))
    env = dict(os.environ)
    env.update({
        "QEMU_NET": "-nic user,model=virtio-net-pci",
        "APPEND_EXTRA": f"slopnet.port={server.port} slopnet.dns={dns.port}",
        "BANNER": "slopnet-selftest: PASS",
        "BANNER_PREFIX": "[selftest] ",
        "BANNER_WHOLE": "1",
        "FAIL_PATTERN": "slopnet-selftest: FAIL",
        "EXPECT": "poweroff",
    })
    env.setdefault("LABEL", "QEMU boot (slopnet network)")
    status = subprocess.run(["sh", os.environ.get("RUN_QEMU", ROOT / "scripts/run-qemu.sh"), "test"],
                            env=env).returncode
    server.close()
    dns.close()
    transports = sorted({q[1] for q in dns.queries()})
    if status == 0 and server.connections == 0:
        print(f"{env['LABEL']}: FAIL: the guest never connected to the host server",
              file=sys.stderr)
        return 1
    if status == 0 and transports != ["tcp", "udp"]:
        print(f"{env['LABEL']}: FAIL: the DNS server saw {transports}, not UDP and TCP",
              file=sys.stderr)
        return 1
    if status == 0:
        print(f"{env['LABEL']}: host server accepted {server.connections} connections; "
              f"the DNS server answered {len(dns.queries())} queries over UDP and TCP")
    return status


if __name__ == "__main__":
    sys.exit(main())
