"""Scripted DNS server for the sloplibc resolver tests (Stage 9 criterion 4, D-073).

Test tooling only: it runs on the build host, bound to loopback, while a test runs.
It answers over UDP and TCP on one port of each given address. What it answers is
decided by the query name (see SCRIPT below), so each test case is one name. Every
query is logged as (server index, "udp"|"tcp", name, type).

Messages are built by hand from RFC 1035 §4 so that broken replies (wrong IDs,
compression loops, truncation) can be produced on purpose.
"""

from __future__ import annotations

import socket
import struct
import threading

A, CNAME, AAAA = 1, 5, 28
IN = 1


def wire(name: str) -> bytes:
    out = b""
    for label in name.rstrip(".").split("."):
        if label:
            out += bytes([len(label)]) + label.encode()
    return out + b"\0"


def a(text: str) -> bytes:
    return socket.inet_pton(socket.AF_INET, text)


def aaaa(text: str) -> bytes:
    return socket.inet_pton(socket.AF_INET6, text)


def rr(owner: bytes, rtype: int, rdata: bytes, ttl: int = 60) -> bytes:
    return owner + struct.pack(">HHIH", rtype, IN, ttl, len(rdata)) + rdata


def reply(qid: int, question: bytes, answers: list[bytes] = (), rcode: int = 0,
          tc: bool = False, qdcount: int = 1) -> bytes:
    flags = 0x8180 | rcode | (0x0200 if tc else 0)
    header = struct.pack(">HHHHHH", qid, flags, qdcount, len(answers), 0, 0)
    return header + (question if qdcount else b"") + b"".join(answers)


QNAME_PTR = b"\xc0\x0c"  # compression pointer to the question name at offset 12


def parse_query(data: bytes):
    """(id, lower-case name, type, question bytes) or None."""
    if len(data) < 17:
        return None
    qid, flags, qd = struct.unpack(">HHH", data[:6])
    if flags & 0x8000 or qd != 1:
        return None
    pos, labels = 12, []
    while pos < len(data) and data[pos] != 0:
        n = data[pos]
        if n > 63 or pos + 1 + n > len(data):
            return None
        labels.append(data[pos + 1:pos + 1 + n].decode("ascii", "replace"))
        pos += 1 + n
    if pos + 5 > len(data):
        return None
    qtype = struct.unpack(">H", data[pos + 1:pos + 3])[0]
    return qid, ".".join(labels).lower(), qtype, data[12:pos + 5]


def answer_for(server: int, transport: str, qid: int, name: str, qtype: int,
               question: bytes):
    """A list of actions: ("send", bytes), ("spoof", bytes) or nothing (drop)."""
    def ok(answers):
        return [("send", reply(qid, question, answers))]

    def addrs(v4, v6):
        if qtype == A:
            return [rr(QNAME_PTR, A, a(x)) for x in v4]
        if qtype == AAAA:
            return [rr(QNAME_PTR, AAAA, aaaa(x)) for x in v6]
        return []

    if name == "a.test":
        return ok(addrs(["192.0.2.1"], ["2001:db8::1"]))
    if name == "local.test":
        # Loopback, for the TCP connect tests: IPv6 first in the AAAA answer.
        return ok(addrs(["127.0.0.1"], ["::1"]))
    if name == "multi.test":
        return ok(addrs(["192.0.2.10", "192.0.2.11"], []))
    if name == "v4only.test":
        return ok(addrs(["192.0.2.12"], []))
    if name == "alias.test":
        # alias.test CNAME mid.test (the target compressed onto the question's "test"
        # label at offset 18), mid.test CNAME a.test, then a.test's address.
        mid = b"\x03mid\xc0\x12"
        final = addrs(["192.0.2.1"], ["2001:db8::1"])
        final = [wire("a.test") + r[2:] for r in final]
        return ok([rr(QNAME_PTR, CNAME, mid), rr(wire("mid.test"), CNAME, wire("a.test"))]
                  + final)
    if name == "order.test":
        # The address comes before the CNAME that leads to it.
        final = [wire("a.test") + r[2:] for r in addrs(["192.0.2.1"], ["2001:db8::1"])]
        return ok(final + [rr(QNAME_PTR, CNAME, wire("a.test"))])
    if name == "cnameloop.test":
        return ok([rr(QNAME_PTR, CNAME, wire("loop2.test")),
                   rr(wire("loop2.test"), CNAME, wire("cnameloop.test"))])
    if name == "nx.test":
        return [("send", reply(qid, question, rcode=3))]
    if name == "nodata.test":
        return ok([])
    if name == "servfail.test":
        if server == 0:
            return [("send", reply(qid, question, rcode=2))]
        return ok(addrs(["192.0.2.20"], []))
    if name == "allfail.test":
        return [("send", reply(qid, question, rcode=2))]
    if name == "refused.test":
        # REFUSED without the question, as some servers send it.
        if server == 0:
            return [("send", reply(qid, question, rcode=5, qdcount=0))]
        return ok(addrs(["192.0.2.24"], []))
    if name == "slow.test":
        return [] if server == 0 else ok(addrs(["192.0.2.21"], []))
    if name == "silent.test":
        return []
    if name == "badid.test":
        wrong = reply(qid ^ 0x5555, question, [rr(QNAME_PTR, A, a("198.51.100.66"))])
        return [("send", wrong)] + ok(addrs(["192.0.2.22"], []))
    if name == "spoof.test":
        fake = reply(qid, question, [rr(QNAME_PTR, A, a("198.51.100.66"))])
        return [("spoof", fake)] + ok(addrs(["192.0.2.23"], []))
    if name == "wrongq.test":
        other = wire("other.test") + question[-4:]
        bad = reply(qid, other, [rr(QNAME_PTR, A, a("198.51.100.66"))])
        return [("send", bad)] + ok(addrs(["192.0.2.25"], []))
    if name == "loop.test":
        # The answer's owner name is a pointer to itself.
        head = reply(qid, question)
        at = len(head)
        loop = bytes([0xC0 | (at >> 8), at & 0xFF])
        msg = bytearray(reply(qid, question, [rr(loop, A, a("198.51.100.66"))]))
        return [("send", bytes(msg))]
    if name == "fwdptr.test":
        head = reply(qid, question)
        at = len(head) + 2  # points forward, into its own type field
        ptr = bytes([0xC0 | (at >> 8), at & 0xFF])
        return [("send", reply(qid, question, [rr(ptr, A, a("198.51.100.66"))]))]
    if name == "short.test":
        return [("send", reply(qid, question, [rr(QNAME_PTR, A, b"\x01\x02")]))]
    if name == "trunc.test":
        if transport == "udp":
            return [("send", reply(qid, question, tc=True))]
        return ok(addrs(["192.0.2.30", "192.0.2.31", "192.0.2.32"], []))
    if name == "big.test":
        if transport == "udp":
            return [("send", reply(qid, question, tc=True))]
        return ok(addrs([f"192.0.2.{100 + i}" for i in range(40)], []))
    return [("send", reply(qid, question, rcode=3))]


class DnsServer:
    """UDP and TCP on the same port of every address in `hosts`."""

    def __init__(self, hosts=("127.0.0.1",), script=answer_for):
        self.script = script
        self.log: list[tuple[int, str, str, int]] = []
        self.lock = threading.Lock()
        self.socks: list[socket.socket] = []
        for _ in range(50):
            try:
                self._bind(hosts)
                break
            except OSError:
                self._close_all()
        else:
            raise OSError("no free port on " + ", ".join(hosts))
        self.spoofer = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.spoofer.bind((hosts[0], 0))
        self.threads = []
        for index, kind, sock in self.endpoints:
            target = self._serve_udp if kind == "udp" else self._serve_tcp
            t = threading.Thread(target=target, args=(index, sock), daemon=True)
            t.start()
            self.threads.append(t)

    def _bind(self, hosts):
        self.endpoints = []
        port = 0
        for index, host in enumerate(hosts):
            u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.socks.append(u)
            u.bind((host, port))
            port = u.getsockname()[1]
            t = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.socks.append(t)
            t.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            t.bind((host, port))
            t.listen(8)
            self.endpoints += [(index, "udp", u), (index, "tcp", t)]
        self.port = port

    def _close_all(self):
        for s in self.socks:
            s.close()
        self.socks = []

    def queries(self, name=None):
        with self.lock:
            return [q for q in self.log if name is None or q[2] == name]

    def _record(self, index, transport, parsed):
        with self.lock:
            self.log.append((index, transport, parsed[1], parsed[2]))

    def _serve_udp(self, index, sock):
        while True:
            try:
                data, peer = sock.recvfrom(4096)
            except OSError:
                return
            parsed = parse_query(data)
            if parsed is None:
                continue
            self._record(index, "udp", parsed)
            for action, payload in self.script(index, "udp", *parsed):
                try:
                    if action == "spoof":
                        self.spoofer.sendto(payload, peer)
                    else:
                        sock.sendto(payload, peer)
                except OSError:
                    pass

    def _serve_tcp(self, index, sock):
        while True:
            try:
                conn, _ = sock.accept()
            except OSError:
                return
            with conn:
                conn.settimeout(5)
                try:
                    head = conn.recv(2)
                    if len(head) < 2:
                        continue
                    want = struct.unpack(">H", head)[0]
                    data = b""
                    while len(data) < want:
                        chunk = conn.recv(want - len(data))
                        if not chunk:
                            break
                        data += chunk
                    parsed = parse_query(data)
                    if parsed is None:
                        continue
                    self._record(index, "tcp", parsed)
                    for action, payload in self.script(index, "tcp", *parsed):
                        if action == "send":
                            conn.sendall(struct.pack(">H", len(payload)) + payload)
                except OSError:
                    pass

    def close(self):
        self._close_all()
        self.spoofer.close()
