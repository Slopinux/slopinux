"""Private TLS endpoint reachable only over QEMU's test network and host loopback."""
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import re
import ssl
import subprocess
import threading


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def reply(self, body):
        data = json.dumps(body).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        for part in (data[:7], data[7:]):
            self.wfile.write(b"%x\r\n" % len(part) + part + b"\r\n")
        self.wfile.write(b"0\r\n\r\n")

    def do_GET(self):
        if self.path != "/inference/go/v1/models" or "Authorization" in self.headers:
            return self.send_error(400)
        self.reply({"data": [{"type": "chat", "id": "fixture-chat"}]})

    def do_POST(self):
        self.server.posts += 1
        session = self.headers.get("x-opencode-session", "")
        size = int(self.headers.get("Content-Length", "0"))
        if not (self.path == "/inference/go/openai/v1/chat/completions"
                and self.headers.get("Authorization") == "Bearer dummy-token"
                and self.headers.get("User-Agent") == "slopai/0.1.0"
                and re.fullmatch("slopai-[a-f0-9]{32}", session)
                and 0 < size < 4096):
            return self.send_error(400)
        data = json.loads(self.rfile.read(size))
        if data.get("model") != "fixture-chat" or data.get("stream") is not False:
            return self.send_error(400)
        messages = data["messages"][1:]
        first = {"role": "user", "content": 'Explain "C"'}
        if messages == [first]:
            self.server.session = session
            text = "first answer"
        elif messages == [first, {"role": "assistant", "content": "first answer"},
                          {"role": "user", "content": "More"}] and session == self.server.session:
            text = "second answer"
        elif messages == [{"role": "user", "content": "Reset"}] and session != self.server.session:
            text = "fresh answer"
        elif messages == [{"role": "user", "content": "Bad"}]:
            return self.send_error(401)
        else:
            return self.send_error(400)
        self.reply({"choices": [{"message": {"content": text}}]})


@contextmanager
def fixture(stage, etc):
    def openssl(*args):
        subprocess.run(["openssl", *args], cwd=stage, check=True, timeout=10)

    key = ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-noenc"]
    openssl("req", "-x509", *key, "-keyout", "ca.key", "-out", etc / "slopai.pem",
            "-subj", "/CN=Slopai test CA", "-days", "2", "-addext", "basicConstraints=critical,CA:TRUE",
            "-addext", "keyUsage=critical,keyCertSign,cRLSign")
    openssl("req", "-x509", *key, "-keyout", "other.key", "-out", etc / "other.pem",
            "-subj", "/CN=Unrelated CA", "-days", "2", "-addext", "basicConstraints=critical,CA:TRUE",
            "-addext", "keyUsage=critical,keyCertSign,cRLSign")
    openssl("req", "-new", *key, "-keyout", "server.key", "-out", "server.csr", "-subj", "/CN=opencode.ai")
    (stage / "ext").write_text("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
                               "extendedKeyUsage=serverAuth\nsubjectAltName=DNS:opencode.ai\n")
    openssl("x509", "-req", "-in", "server.csr", "-CA", etc / "slopai.pem", "-CAkey", "ca.key",
            "-set_serial", "2", "-days", "1", "-extfile", "ext", "-out", "server.pem")
    (etc / "hosts").write_text("10.0.2.100 opencode.ai\n")
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.set_alpn_protocols(["http/1.1"])
    context.load_cert_chain(stage / "server.pem", stage / "server.key")
    with HTTPServer(("127.0.0.1", 0), Handler) as http:
        http.socket = context.wrap_socket(http.socket, server_side=True)
        http.posts = 0
        threading.Thread(target=http.serve_forever, daemon=True).start()
        try:
            # A socket chardev would reuse one closed connection after the first request.
            yield (",restrict=on,guestfwd=tcp:10.0.2.100:443-cmd:"
                   f"python3 -B slopai/tests/forward.py {http.server_port}")
            if http.posts != 4:
                raise RuntimeError(f"expected exactly four authenticated POSTs, got {http.posts}")
        finally:
            http.shutdown()
