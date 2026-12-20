"""Loopback-only OpenAI-compatible test endpoint; no provider credentials."""
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import os
from pathlib import Path
import tempfile
import threading


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        size = int(self.headers.get("Content-Length", 0))
        if not 0 < size <= 2**20 or self.path != "/v1/chat/completions":
            self.send_error(400)
            return
        body = json.loads(self.rfile.read(size))
        if body.get("model") != "echo" or r"Ping from\nSlopinux" not in str(body.get("messages")):
            self.send_error(400)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        for text, reason in [("SERIAL_OK", None), ("", "stop")]:
            chunk = {"id": "test", "model": "echo", "created": 1,
                     "object": "chat.completion.chunk",
                     "choices": [{"index": 0, "delta": {"content": text}, "finish_reason": reason}]}
            self.wfile.write(f"data: {json.dumps(chunk)}\n\n".encode())
        self.wfile.write(b"data: [DONE]\n\n")


@contextmanager
def provider(base):
    with tempfile.TemporaryDirectory(dir=base) as tmp, HTTPServer(("127.0.0.1", 0), Handler) as http:
        root = Path(tmp).resolve()
        config = {"providers": {"fixture": {
            "name": "Fixture", "env": ["FIXTURE_KEY"],
            "package": "@opencode/ai/providers/openai-compatible",
            "settings": {"baseURL": f"http://127.0.0.1:{http.server_port}/v1"},
            "models": {"echo": {"name": "Echo"}}}}}
        (root / "opencode.json").write_text(json.dumps(config))
        threading.Thread(target=http.serve_forever, daemon=True).start()
        try:
            yield root, {"HOME": str(root), "TMPDIR": str(root), "PATH": os.environ["PATH"],
                         "FIXTURE_KEY": "test", "NO_COLOR": "1"}
        finally:
            http.shutdown()
