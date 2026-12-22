#!/usr/bin/env python3
"""Check the decision records: docs/DECISIONS.md and docs/<component>/DECISIONS.md.

Fails when a decision number has more than one heading, when a heading is
malformed, or when the index in docs/DECISIONS.md does not list exactly the
D-NNN headings that exist (same number, same title, same file). See D-122.
A component's new entries are numbered <component>-001, -002, ... within its
file and are not indexed; D-NNN above D-233 belongs to the main file (D-234).

Usage: check-decisions.py [DOCS_DIR]   (default: docs)
"""
import re
import sys
from pathlib import Path

HEADING = re.compile(r"^## (D-\d{3}) — (.+)$")
LOCAL = re.compile(r"^## ([a-z][a-z0-9-]*)-(\d+)\b(.*)$")
LAST_SHARED = 233  # the last D-NNN a component's file may use (D-234)
ROW = re.compile(r"^\| (D-\d{3}) \| (.+) \| (.+) \|$")
LINK = re.compile(r"^\[([a-z0-9-]+)\]\(([a-z0-9-]+)/DECISIONS\.md\)$")


def check(docs: Path) -> list:
    errors = []
    main = docs / "DECISIONS.md"
    files = [main] + sorted(docs.glob("*/DECISIONS.md"))
    headings = {}
    for f in files:
        where = "project" if f == main else f.parent.name
        local = []
        for lineno, line in enumerate(f.read_text().splitlines(), 1):
            m = LOCAL.match(line)
            if m:
                name, num, rest = m.groups()
                if name != where:
                    errors.append(f"{f}:{lineno}: {name}-{num} does not belong in this file")
                elif len(num) != 3 or not re.match(r"^ — \S", rest):
                    errors.append(f"{f}:{lineno}: malformed heading: {line}")
                else:
                    local.append((int(num), lineno))
                continue
            if line.startswith("## D-"):
                m = HEADING.match(line)
                if not m:
                    errors.append(f"{f}:{lineno}: malformed heading: {line}")
                    continue
                num, title = m.groups()
                if where != "project" and int(num[2:]) > LAST_SHARED:
                    errors.append(f"{f}:{lineno}: {num}: number new entries of this file "
                                  f"{where}-NNN (D-234)")
                    continue
                if num in headings:
                    prev = headings[num]
                    errors.append(f"{f}:{lineno}: {num} already used in {prev[2]}:{prev[3]}")
                    continue
                headings[num] = (title.strip(), where, f, lineno)
        for want, (num, lineno) in enumerate(sorted(local), 1):
            if num != want:
                errors.append(f"{f}:{lineno}: {where}-{num:03d} is repeated or skips a number")
                break

    index = {}
    in_index = False
    for lineno, line in enumerate(main.read_text().splitlines(), 1):
        if line == "## Index":
            in_index = True
            continue
        if in_index and (line.startswith("## ") or line == "---"):
            break
        if not in_index or not line.startswith("| D-"):
            continue
        m = ROW.match(line)
        if not m:
            errors.append(f"{main}:{lineno}: malformed index row: {line}")
            continue
        num, title, cell = m.groups()
        if cell == "project (this file)":
            where = "project"
        else:
            lm = LINK.match(cell)
            if not lm or lm.group(1) != lm.group(2):
                errors.append(f"{main}:{lineno}: bad file cell in index row: {cell}")
                continue
            where = lm.group(1)
        if num in index:
            errors.append(f"{main}:{lineno}: {num} listed twice in the index")
            continue
        index[num] = (title.strip(), where)
    if not in_index:
        errors.append(f"{main}: no '## Index' section")

    for num, (title, where, f, lineno) in sorted(headings.items()):
        if num not in index:
            errors.append(f"{f}:{lineno}: {num} is missing from the index in {main}")
        elif index[num] != (title, where):
            errors.append(f"{main}: index row for {num} says {index[num]}, "
                          f"heading says {(title, where)}")
    for num in sorted(set(index) - set(headings)):
        errors.append(f"{main}: index lists {num}, but no file has that heading")
    return errors


def main() -> int:
    docs = Path(sys.argv[1] if len(sys.argv) > 1 else "docs")
    errors = check(docs)
    for e in errors:
        print(f"decisions-check: {e}", file=sys.stderr)
    if errors:
        print(f"decisions-check: FAIL ({len(errors)} problems)", file=sys.stderr)
        return 1
    print("decisions-check: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
