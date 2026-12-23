#!/usr/bin/env python3
"""Check the workflows that components in their own repositories depend on (D-242).

component.yml must use the container image and the package snapshot of ci.yml, so that a
component is built with the tools that built its SDK; read only, and use no secret. The
archive that sdk-release.yml publishes must be the one that ci.yml keeps. Both workflows
must try again when the package archive does not answer (#496): their function is run here
with a pacman that fails. The test then breaks each rule itself and must notice it.

Usage: component-ci-test.py
"""
from pathlib import Path
import re
import subprocess
import sys
import textwrap

WORKFLOWS = Path(__file__).resolve().parents[2] / ".github" / "workflows"


def values(text, key):
    return re.findall(rf"^ *{key}: *(\S.*?) *$", text, re.M)


def retry_problems(name, text):
    """Run the workflow's install() with stand-ins for pacman and sleep."""
    function = re.search(r"^ *install\(\) \{\n.*?^ *\}\n", text, re.M | re.S)
    if not function or re.search(r"^ *pacman -S", text, re.M):
        return [f"{name} runs pacman without install()"]
    problems = []
    for failures, expected in ((0, "0 1"), (2, "0 3"), (99, "1 5")):
        script = f"""set -eu
tries=0
sleep() {{ :; }}
pacman() {{ tries=$((tries + 1)); [ "$*" = "-S a --noconfirm --needed" ] && [ $tries -gt {failures} ]; }}
{textwrap.dedent(function[0])}
status=0; install -S a || status=$?
echo $status $tries"""
        result = subprocess.run(["bash", "-c", script], capture_output=True, text=True)
        if result.stdout.strip() != expected:
            problems.append(f"{name}: install() with {failures} failures: "
                            f"{result.stdout}{result.stderr}")
    return problems


def check(ci, component, release):
    problems = retry_problems("ci.yml", ci) + retry_problems("component.yml", component)
    for key in ("image", "ARCH_SNAPSHOT"):
        ours, theirs = values(ci, key), values(component, key)
        if len(ours) != 1 or ours != theirs:
            problems.append(f"{key}: ci.yml has {ours}, component.yml {theirs}")
    code = re.sub(r"^ *#.*$", "", component, flags=re.M)
    if re.findall(r"^ *permissions:.*\n((?: +\S.*\n)*)", code, re.M) != ["  contents: read\n"]:
        problems.append("component.yml may do more than read the repository")
    if "secrets" in code or "github.token" in code:
        problems.append("component.yml uses a secret")
    kept = re.search(r"name: sdk\n +path: \S+ \S+ \S+/(slopinux-sdk-\*\.tar\.gz)\n", ci)
    if not kept or "--name sdk --dir sdk" not in release or \
            'file="slopinux-$GITHUB_REF_NAME.tar.gz"' not in release:
        problems.append("sdk-release.yml does not publish the archive that ci.yml keeps")
    return problems


def main():
    texts = [(WORKFLOWS / name).read_text()
             for name in ("ci.yml", "component.yml", "sdk-release.yml")]
    failures = check(*texts)
    image, snapshot = values(texts[0], "image")[0], values(texts[0], "ARCH_SNAPSHOT")[0]
    breaks = (
        (0, image, "archlinux:other", "image"),
        (1, image, "archlinux:other", "image"),
        (0, snapshot, '"2020/01/01"', "ARCH_SNAPSHOT"),
        (1, "contents: read", "contents: write", "may do more"),
        (1, "contents: read\n", "contents: read\n  packages: write\n", "may do more"),
        (1, "  test:\n", "  test:\n    permissions:\n      contents: write\n", "may do more"),
        (1, "make run-tests\n", "echo ${{ secrets.KEY }}\n", "uses a secret"),
        (0, "name: sdk\n", "name: kit\n", "does not publish"),
        (2, "--name sdk ", "--name kit ", "does not publish"),
        (0, "install -Syy", "pacman -Syy", "without install()"),
        (1, "install -Suu", "pacman -Suu", "without install()"),
        (1, "&& return\n", "|| return\n", "install() with"),
    )
    for number, old, new, message in breaks:
        changed = list(texts)
        changed[number] = changed[number].replace(old, new)
        if changed[number] == texts[number]:
            failures.append(f"the test cannot change {old!r}")
        elif not any(message in p for p in check(*changed)):
            failures.append(f"not noticed: {new!r} instead of {old!r}")
    for failure in failures:
        print(f"component-ci-test: FAIL: {failure}", file=sys.stderr)
    if failures:
        return 1
    print(f"component-ci-test: PASS ({len(breaks)} changes noticed)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
