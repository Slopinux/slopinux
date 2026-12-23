#!/usr/bin/env python3
"""Say whether a pull request changes documentation only (D-236).

CI skips the long jobs for such a pull request. Documentation is Markdown below docs/, at
the top of the repository, or a component's README.md; nothing the build or a suite reads,
except the decision records, which CI's short job checks. Any other path, an empty change
and any git error count as code.

Usage: docs-only.py BASE HEAD      (commits; prints docs_only=true or docs_only=false)
"""

import re
import subprocess
import sys

DOCS = re.compile(r"(docs/(.+/)?[^/]+|[^/]+|[^/]+/README)\.md")


def docs_only(paths):
    return bool(paths) and all(DOCS.fullmatch(p) for p in paths)


def changed(base, head, cwd=None):
    """Every path the head changes since it left the base; a rename gives both names, and
    a path that is or becomes something else than a plain file counts under a name that
    is no documentation."""
    raw = subprocess.run(
        ["git", "diff", "--raw", "--no-renames", "--no-abbrev", "-z", f"{base}...{head}"],
        cwd=cwd, check=True, capture_output=True).stdout.decode("utf-8", "surrogateescape")
    fields = raw.split("\0")[:-1]
    paths = []
    for meta, path in zip(fields[::2], fields[1::2], strict=True):
        modes = meta[1:].split()[:2]
        paths.append(path if set(modes) <= {"100644", "000000"} else f"{path} ({modes})")
    return paths


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: docs-only.py BASE HEAD")
    paths = changed(sys.argv[1], sys.argv[2])
    for path in paths:
        print(f"docs-only: {path}", file=sys.stderr)
    print(f"docs_only={'true' if docs_only(paths) else 'false'}")


if __name__ == "__main__":
    main()
