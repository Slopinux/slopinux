#!/usr/bin/env python3
"""Tests for scripts/check-decisions.py (D-122, D-234).

Builds small decision trees in a temporary directory under build/ and checks
that a consistent tree passes and that each kind of inconsistency is reported.
"""

import importlib.util
import shutil
import sys
import tempfile
from pathlib import Path

NAME = "decisions-check-test"
ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("check_decisions", ROOT / "scripts" / "check-decisions.py")
cd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cd)

failures = 0
checks = 0


def tree(base, main_index, main_body, comps):
    docs = Path(tempfile.mkdtemp(dir=base))
    rows = "\n".join(main_index)
    (docs / "DECISIONS.md").write_text(
        f"# Decisions\n\n## Index\n\n| Decision | Title | File |\n|---|---|---|\n{rows}\n\n---\n\n{main_body}")
    for comp, body in comps.items():
        (docs / comp).mkdir()
        (docs / comp / "DECISIONS.md").write_text(f"# {comp} decisions\n\n---\n\n{body}")
    return docs


def expect(name, docs, fragment):
    global failures, checks
    checks += 1
    errors = cd.check(docs)
    if fragment is None:
        ok = errors == []
    else:
        ok = any(fragment in e for e in errors)
    if not ok:
        failures += 1
        print(f"{NAME}: FAIL: {name}: errors={errors}", file=sys.stderr)


def main():
    build = ROOT / "build" / "decisions-check-test"
    build.mkdir(parents=True, exist_ok=True)
    base = tempfile.mkdtemp(dir=build)
    try:
        good_rows = ["| D-001 | Rules | project (this file) |",
                     "| D-002 | Shell thing | [slopsh](slopsh/DECISIONS.md) |"]
        p_body = "## D-001 — Rules\n\ntext\n"
        s_body = "## D-002 — Shell thing\n\ntext\n"

        expect("consistent tree passes",
               tree(base, good_rows, p_body, {"slopsh": s_body}), None)
        expect("duplicate number across files",
               tree(base, good_rows, p_body + "\n## D-002 — Shell thing\n",
                    {"slopsh": s_body}), "already used")
        expect("heading missing from index",
               tree(base, good_rows[:1], p_body, {"slopsh": s_body}), "missing from the index")
        expect("index row without heading",
               tree(base, good_rows + ["| D-003 | Gone | project (this file) |"],
                    p_body, {"slopsh": s_body}), "no file has that heading")
        expect("title mismatch",
               tree(base, ["| D-001 | Other | project (this file) |", good_rows[1]],
                    p_body, {"slopsh": s_body}), "index row for D-001")
        expect("wrong file in index",
               tree(base, [good_rows[0], "| D-002 | Shell thing | [spam](spam/DECISIONS.md) |"],
                    p_body, {"slopsh": s_body}), "index row for D-002")
        expect("malformed heading",
               tree(base, good_rows, p_body + "\n## D-9 — bad\n", {"slopsh": s_body}),
               "malformed heading")
        expect("duplicate index row",
               tree(base, good_rows + [good_rows[0]], p_body, {"slopsh": s_body}),
               "listed twice")
        expect("mismatched link",
               tree(base, [good_rows[0], "| D-002 | Shell thing | [slopsh](spam/DECISIONS.md) |"],
                    p_body, {"slopsh": s_body}), "bad file cell")

        def local(name, text, fragment):
            expect(name, tree(base, good_rows, p_body, {"slopsh": s_body + text}), fragment)

        local("component numbers in any order need no index row",
              "\n## slopsh-002 — Two\n\n## slopsh-001 — One\n", None)
        local("repeated component number",
              "\n## slopsh-001 — One\n\n## slopsh-001 — Again\n", "repeated or skips")
        local("skipped component number", "\n## slopsh-002 — Two\n", "repeated or skips")
        local("another component's number", "\n## spam-001 — One\n", "does not belong")
        local("short component number", "\n## slopsh-1 — One\n", "malformed heading")
        local("component heading without a title", "\n## slopsh-001\n", "malformed heading")
        expect("component number in the main file",
               tree(base, good_rows, p_body + "\n## slopsh-001 — One\n", {"slopsh": s_body}),
               "does not belong")
        shared = [good_rows[0], "| D-{} | Shell thing | [slopsh](slopsh/DECISIONS.md) |"]
        for num, fragment in ((233, None), (234, "number new entries")):
            expect(f"D-{num} in a component file",
                   tree(base, [shared[0], shared[1].format(num)], p_body,
                        {"slopsh": f"## D-{num} — Shell thing\n"}), fragment)
    finally:
        shutil.rmtree(base)

    if failures:
        print(f"{NAME}: FAIL ({failures}/{checks})", file=sys.stderr)
        return 1
    print(f"{NAME}: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
