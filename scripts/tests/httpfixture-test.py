#!/usr/bin/env python3
"""Unit tests for the message helpers of tests/spam/httpfixture.py.

`answered_status(message, code)` tells whether a SPAM error message reports that a
server answered with an HTTP status. SPAM words that in two ways: the download
library's "server answered 404" (spam/src/http.rs) and the repository layer's "the
server answered HTTP status 404" (spam/src/repo_config.rs). The messages also carry
addresses ("127.0.0.1:40487: ...", "http://127.0.0.1:40404/..."), so a bare "404"
substring test can be tripped by a port: the HTTP repository suite once failed on
"repository update failed: exp (127.0.0.1:40487: root metadata has expired)".
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests" / "spam"))
import httpfixture  # noqa: E402

NAME = "httpfixture-test"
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
        "I/O error 404",
        "none of root metadata versions 1 to 404 has the given SHA-256",
    ]:
        check(f"not a 404: {message}", not answered(message, 404), message)
    # Both wordings SPAM uses, with and without an address in front or around.
    for message in [
        "server answered 404",
        "127.0.0.1:40487: server answered 404",
        "source 1: downloading http://127.0.0.1:40404/web-2.0.tar.gz failed: server answered 404",
        "the server answered HTTP status 404",
        "repository update failed: exp (127.0.0.1:40487: the server answered HTTP status 404)",
    ]:
        check(f"a 404: {message}", answered(message, 404), message)
        check(f"not a 500: {message}", not answered(message, 500), message)
        check(f"not a 40: {message}", not answered(message, 40), message)
    # A longer code that starts with the one asked for is another code.
    check("4040 is not 404", not answered("server answered 4040", 404))
    check("HTTP status 4041 is not 404", not answered("the server answered HTTP status 4041", 404))
    check("500 is 500", answered("127.0.0.1:40500: server answered 500", 500))
    if failures:
        print(f"{NAME}: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"{NAME}: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
