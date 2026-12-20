"""Private TLS endpoint reachable only over QEMU's test network and host loopback."""
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import re
import ssl
import subprocess
import threading


STEPS = [
    ("shell", {"command": "echo created > ai-test.txt; echo ready"}, "exit 0\nready\n"),
    ("read_file", {"path": "ai-test.txt"}, "created\n"),
    ("shell", {"command": "echo changed > ai-test.txt"}, "User denied execution."),
    ("shell", {"command": "echo private"}, "User withheld tool output."),
    ("read_file", {"path": "../ai-test.txt"}, "Tool error: only relative paths without .. are accepted"),
    ("read_file", {"path": "ai-test.txt"}, "created\n"),
    ("shell", {"command": "echo seventh"}, "exit 0\nseventh\n"),
]
LIMITS = [
    ("shell", {"command": "cat /dev/zero"}, "Tool error: shell output exceeds 16 KiB"),
    ("shell", {"command": "cat /dev/zero > /dev/null"}, "Tool error: shell timed out"),
    ("shell", {"command": "echo recovered; exit 7"}, "exit 7\nrecovered\n"),
]


def tool_message(steps, index):
    name, args, _ = steps[index]
    return {"role": "assistant", "content": None, "tool_calls": [
        {"type": "function", "id": f"call_{index}",
         "function": {"name": name, "arguments": json.dumps(args)}}]}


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
                and self.headers.get("User-Agent") == "slopai/0.3.0"
                and re.fullmatch("slopai-[a-f0-9]{32}", session)
                and 0 < size < 32768):
            return self.send_error(400)
        data = json.loads(self.rfile.read(size))
        if data.get("model") != "fixture-chat" or data.get("stream") is not False:
            return self.send_error(400)
        messages = data["messages"][1:]
        first = {"role": "user", "content": 'Explain "C"'}
        if messages[-1] == {"role": "user", "content": "Again"}:
            if not data.get("tools") or messages[-2:] != [
                {"role": "assistant", "content": "budget summary"},
                {"role": "user", "content": "Again"},
            ]:
                return self.send_error(400)
            text = "still running"
        elif messages[0]["content"] == "Automatic":
            results = [m for m in messages if m["role"] == "tool"]
            for i, result in enumerate(results):
                if result != {"role": "tool", "tool_call_id": f"call_{i}",
                              "content": "exit 0\nready\n" if i == 0 else "created\n"}:
                    return self.send_error(400)
            if len(results) < 32:
                if not data.get("tools"):
                    return self.send_error(400)
                step = tool_message(STEPS, 0 if not results else 1)
                step["tool_calls"][0]["id"] = f"call_{len(results)}"
                return self.reply({"choices": [{"message": step}]})
            if len(results) != 32 or "tools" in data:
                return self.send_error(400)
            text = "budget summary"
        elif messages[0]["content"] in ("Tools", "Limits"):
            tools = data.get("tools", [])
            if {t["function"]["name"] for t in tools} != {"read_file", "shell"}:
                return self.send_error(400)
            steps = STEPS if messages[0]["content"] == "Tools" else LIMITS
            expected = [messages[0]]
            for i, (_, _, result) in enumerate(steps):
                if messages == expected:
                    return self.reply({"choices": [{"message": tool_message(steps, i)}]})
                expected += [tool_message(steps, i), {"role": "tool", "tool_call_id": f"call_{i}", "content": result}]
            if messages != expected:
                return self.send_error(400)
            text = "agent finished"
        elif "tools" in data:
            return self.send_error(400)
        elif messages == [first]:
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
            if http.posts != 6 + len(STEPS) + len(LIMITS) + 34:
                raise RuntimeError(f"unexpected number of POSTs: {http.posts}")
        finally:
            http.shutdown()
