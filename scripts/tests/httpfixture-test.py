#!/usr/bin/env python3
"""Unit tests for the message helpers of tests/spam/httpfixture.py.

`answered_status(message, code)` tells whether a SPAM error message reports that a
server answered with an HTTP status. SPAM words that in two ways: the download
library's "server answered 404" (spam/src/http.rs) and the repository layer's "the
server answered HTTP status 404" (spam/src/repo_config.rs); the stale short "HTTP 404"
detail is matched too. The messages also carry addresses ("127.0.0.1:40487: ...",
"http://127.0.0.1:40404/..."), so a bare "404" substring test can be tripped by a port
or a path: the HTTP repository suite once failed on
"repository update failed: exp (127.0.0.1:40487: root metadata has expired)".
It also scans every Python test under scripts/tests/ and tests/ for such a bare
substring test of a registered HTTP status code (`"404" in ...`, `"404" not in ...`).
"""

import os
import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests" / "spam"))
import httpfixture  # noqa: E402

NAME = "httpfixture-test"
ROOT = Path(__file__).resolve().parents[2]
# Registered HTTP status codes (RFC 9110 and its updates); other numbers are counts.
STATUS = set(range(100, 104)) | set(range(200, 209)) | {226} | set(range(300, 309)) \
    | set(range(400, 419)) | set(range(421, 427)) | {428, 429, 431, 451} \
    | set(range(500, 509)) | {510, 511}
BARE = re.compile(r"""["']([1-5][0-9][0-9])["']\s+(?:not\s+)?in\b""")


def bare_status_tests(text):
    """Tests such as `"404" in message`: a status code as a bare substring."""
    return [m.group(0) for m in BARE.finditer(text) if int(m.group(1)) in STATUS]


def scan_python_tests(roots, skip=None):
    """Each Python file under the roots with its bare status substring hits."""
    found = []
    for root in roots:
        for path in sorted(root.rglob("*.py")):
            if skip is None or path.resolve() != skip:
                found.append((path, bare_status_tests(path.read_text(errors="replace"))))
    return found


failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if not condition:
        failures += 1
        print(f"{NAME}: FAIL: {name}{': ' + detail if detail else ''}", file=sys.stderr)


def main():
    answered = httpfixture.answered_status
    # The message from the failed CI run: an expiry, no status, a port with 404 in it.
    expired = "repository update failed: exp (127.0.0.1:40487: root metadata has expired)"
    check("an expiry behind port 40487 is not a 404", not answered(expired, 404), expired)
    # Ports and other numbers that contain the code are not a status.
    for message in [
        "127.0.0.1:404: connection failed (errno 111)",
        "127.0.0.1:14040: root metadata has expired",
        "source 1: downloading http://127.0.0.1:40404/web-2.0.tar.gz failed: connection failed (errno 111)",
        "source 1: downloading http://127.0.0.1:8080/404/web-2.0.tar.gz failed: no data received in time",
        "repository update failed: exp (http://127.0.0.1:8080/404/repo: root metadata has expired)",
        "I/O error 404",
        "none of root metadata versions 1 to 404 has the given SHA-256",
    ]:
        check(f"not a 404: {message}", not answered(message, 404), message)
    # Both wordings SPAM uses and the stale short "HTTP 404" detail, with and
    # without an address in front or around.
    for message in [
        "server answered 404",
        "127.0.0.1:40487: server answered 404",
        "source 1: downloading http://127.0.0.1:40404/web-2.0.tar.gz failed: server answered 404",
        "the server answered HTTP status 404",
        "repository update failed: exp (127.0.0.1:40487: the server answered HTTP status 404)",
        "HTTP 404",
        "repository update failed: exp (127.0.0.1:40469: root metadata has expired) HTTP 404",
    ]:
        check(f"a 404: {message}", answered(message, 404), message)
        check(f"not a 500: {message}", not answered(message, 500), message)
        check(f"not a 40: {message}", not answered(message, 40), message)
    # A longer code that starts with the one asked for is another code.
    check("4040 is not 404", not answered("server answered 4040", 404))
    check("HTTP status 4041 is not 404", not answered("the server answered HTTP status 4041", 404))
    check("500 is 500", answered("127.0.0.1:40500: server answered 500", 500))
    # No Python test looks for a bare status code in a message (this file's own
    # examples below are the only ones, so it is left out of the scan).
    for line, found in [('assert "404" not in error["message"]', True), ("ok = '503' in err(res)", True),
                        ('assert "256" in message', False), ("answered_status(message, 404)", False)]:
        check(f"the scan sees {line!r}" if found else f"the scan passes {line!r}",
              bool(bare_status_tests(line)) == found)
    me = Path(__file__).resolve()
    trees = [ROOT / "scripts" / "tests", ROOT / "tests"]
    for path, hits in scan_python_tests(trees, skip=me):
        check(f"no bare status code tested as a substring in {path.relative_to(ROOT)}", not hits, str(hits))
    # A test nested in a subdirectory of either tree is scanned too (issue #375).
    work = Path(__file__).resolve().parents[2] / os.environ.get("BUILD", "build") / "test"
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        base = Path(tmp)
        for tree in trees:
            relative = tree.relative_to(ROOT)
            nested = base / relative / "nested" / "test_status.py"
            nested.parent.mkdir(parents=True)
            nested.write_text('assert "404" not in msg\n')
            caught = any(path.resolve() == nested.resolve() and hits
                         for path, hits in scan_python_tests([base / relative]))
            check(f"the scan catches a nested bare status test in {relative}", caught)
    if failures:
        print(f"{NAME}: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"{NAME}: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
