#!/usr/bin/env python3
"""Test scripts/docs-only.py: what counts as documentation, on names and on real commits.

A mistake here would let CI skip its suites for a change of code, so every kind of path
that must not count is listed. Writes only to BUILD/test.
"""

import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "docs-only.py"
spec = importlib.util.spec_from_file_location("docs_only", SCRIPT)
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)

ENV = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
ENV.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull,
           GIT_AUTHOR_NAME="Test", GIT_AUTHOR_EMAIL="test@example.invalid",
           GIT_COMMITTER_NAME="Test", GIT_COMMITTER_EMAIL="test@example.invalid")
checks = failures = 0


def expect(name, got, want):
    global checks, failures
    checks += 1
    if got != want:
        failures += 1
        print(f"docs-only-test: FAIL: {name}: got {got}, expected {want}")


def names():
    for path in ("docs/STATUS.md", "docs/spam/LIVE-REPO.md", "README.md", "AGENTS.md",
                 "slopcc-build/README.md"):
        expect(path, d.docs_only([path]), True)
    for path in ("Makefile", "LICENSE", "slopcc-build/slopcc.lock", ".github/workflows/ci.yml",
                 "scripts/docs-only.py", "docs/tool.py", "docs/x.md.sh", "docs/.md/run.sh",
                 "tests/spam/data/README", "tests/spam/data/README.md", "config/slop/a/README.md",
                 "slopsh/notes.md", "docs/a.md\nMakefile", "docsx/a/b.md", "docs/.md", ""):
        expect(repr(path), d.docs_only([path]), False)
    expect("no path", d.docs_only([]), False)
    expect("a mixed change", d.docs_only(["README.md", "slopsh/main.c"]), False)


def commits(work):
    def git(*args):
        return subprocess.run(["git", *args], cwd=work, env=ENV, check=True,
                              capture_output=True, text=True).stdout.strip()

    def commit(change):
        git("checkout", "-q", "--detach", base)
        change()
        git("add", "-A")
        git("commit", "-q", "--allow-empty", "-m", "change")
        return git("rev-parse", "HEAD")

    def run(a, b):
        r = subprocess.run([sys.executable, "-B", SCRIPT, a, b], cwd=work, env=ENV,
                           capture_output=True, text=True)
        return r.stdout.strip() if r.returncode == 0 else "error"

    git("init", "-q")
    (work / "docs").mkdir()
    (work / "docs/a.md").write_text("text\n" * 20)
    (work / "main.c").write_text("code\n" * 20)
    git("add", "-A")
    git("commit", "-q", "-m", "base")
    base = git("rev-parse", "HEAD")
    yes, no = "docs_only=true", "docs_only=false"
    doc = commit(lambda: (work / "docs/a.md").write_text("new\n"))
    code = commit(lambda: (work / "main.c").write_text("new\n"))
    expect("a changed document", run(base, doc), yes)
    expect("a deleted document", run(base, commit((work / "docs/a.md").unlink)), yes)
    expect("changed code", run(base, code), no)
    expect("deleted code", run(base, commit((work / "main.c").unlink)), no)
    expect("code renamed to a document",
           run(base, commit(lambda: (work / "main.c").rename(work / "docs/b.md"))), no)
    expect("an executable document",
           run(base, commit(lambda: (work / "docs/a.md").chmod(0o755))), no)

    def link():
        (work / "docs/a.md").unlink()
        (work / "docs/a.md").symlink_to("../main.c")
    expect("a document replaced by a link", run(base, commit(link)), no)
    expect("no change", run(base, base), no)
    # The base branch moved on: only the head's own changes count.
    expect("code changed on the base only", run(code, doc), yes)
    expect("a document changed on the base only", run(doc, code), no)
    expect("an unknown commit", run("0" * 40, doc), "error")


def main():
    base = Path(os.environ.get("BUILD", ROOT / "build")) / "test"
    base.mkdir(parents=True, exist_ok=True)
    names()
    with tempfile.TemporaryDirectory(dir=base) as tmp:
        commits(Path(tmp))
    if failures:
        print(f"docs-only-test: FAIL ({failures} of {checks} checks)")
        return 1
    print(f"docs-only-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
