"""Rejections before DNS or sending an API key."""
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1])


def reject(args, reason):
    p = subprocess.run([binary, *args], input=b"", capture_output=True, timeout=5)
    if p.returncode != 1 or reason not in p.stderr or b"dummy-token" in p.stderr + p.stdout:
        raise RuntimeError(f"unexpected result for {args}")


reject(["chat", "model\r\nInjected: test"], b"invalid model")
reject(["ask", "model", "test"], b"terminal")
reject(["agent", "model"], b"interactive terminal")
reject(["--yolo", "chat", "model"], b"requires agent")
reject(["agent", "--yolo"], b"requires agent")
reject(["--yolo", "agent", "model"], b"terminal or --key-file")
with tempfile.TemporaryDirectory(dir=binary.parent) as tmp:
    key = Path(tmp) / "key"
    key.write_bytes(b"dummy-token\nInjected: value")
    key.chmod(0o600)
    args = ["--key-file", key, "ask", "model", "test"]
    reject(args, b"invalid API key format")
    key.chmod(0o644)
    reject(args, b"private key file")
print("slopai-test: PASS")
