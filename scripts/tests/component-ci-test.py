#!/usr/bin/env python3
"""Check the workflows that components in their own repositories depend on (D-242).

component.yml must use the container image and the package snapshot of ci.yml, so that a
component is built with the tools that built its SDK; read only, and use no secret. The
archive that sdk-release.yml publishes must be the one that a successful run of ci.yml on main
kept for the tagged commit; that workflow never runs in a pull request. ci.yml and component.yml
must try again when the package archive does not answer (#496): their function is run here
with a pacman that fails. component.yml must install Rust as ci.yml does, in the version of the
SDK's toolchain.mk, and only for a repository with Rust sources (D-254) or for slopcc's jobs
in a checkout of this repository, which must run all of its system- targets (D-255). The test
then breaks each rule itself and must notice it.

Usage: component-ci-test.py
"""
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap

WORKFLOWS = Path(__file__).resolve().parents[2] / ".github" / "workflows"
TOOLCHAIN = Path(__file__).resolve().parents[1] / "toolchain.mk"
# The last three are the system- targets of settings.mk in slopcc's repository (D-255).
PARTS = ["check, run-tests and release", "system-check", "system-stage2", "system-stage2-opt"]
# The steps of sdk-release.yml, however its lines are broken: which run's archive it takes,
# what stops it and what it publishes. Change it here too, after a review.
RELEASE = """
- name: Publish the archive that CI tested
run: |
set -euo pipefail
[[ "$GITHUB_REF_NAME" =~ ^sdk-[1-9][0-9]{0,8}$ ]] ||
{ echo "$GITHUB_REF_NAME is not sdk-N" >&2; exit 1; }
commit=$(gh api "repos/$GH_REPO/commits/$GITHUB_REF_NAME" --jq .sha)
run=$(gh run list --workflow ci.yml --event push --branch main --commit "$commit"
--status success --limit 1 --json databaseId --jq '.[].databaseId')
[[ -n "$run" ]] || { echo "no successful CI run on main for $commit" >&2; exit 1; }
gh run download "$run" --name sdk --dir sdk
cd sdk
file="slopinux-$GITHUB_REF_NAME.tar.gz"
[[ "$(ls)" == "$file" ]] || { echo "expected $file, CI made $(ls)" >&2; exit 1; }
sum=$(sha256sum "$file")
gh release create "$GITHUB_REF_NAME" "$file" --verify-tag --latest=false
--title "SDK ${GITHUB_REF_NAME#sdk-}" --notes "Built and tested by CI run $run on $commit.
SHA-256: \\`${sum%% *}\\`"
"""


def values(text, key):
    return re.findall(rf"^ *{key}: *(\S.*?) *$", text, re.M)


def retry_problems(name, text):
    """Run the workflow's install() with stand-ins for pacman and sleep."""
    function = re.search(r"^ *install\(\) \{\n.*?^ *\}\n", text, re.M | re.S)
    # Only pacman -Q needs no second try. pacman-key and the paths in actions/cache are not pacman.
    others = re.sub(r"^ *#.*$", "", text.replace(function[0], "") if function else "", flags=re.M)
    if not function or re.search(r"(?<![\w-])pacman\s+(?!-Q\s)", others):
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


def commands(text, step):
    """The commands of a workflow's step, without comments, or None."""
    found = re.search(rf"^      - name: {re.escape(step)}\n(?:        \S.*\n|          .*\n)*?"
                      r"        run: \|\n((?:          .*\n|\n)+)", text, re.M)
    return found and re.sub(r"^#.*\n", "", textwrap.dedent(found[1]).strip() + "\n", flags=re.M)


def rust_problems(ci, component):
    """Run the step that reads the Rust version in directories with and without Rust."""
    ours, theirs = commands(ci, "Install Rust"), commands(component, "Install Rust")
    problems = [] if ours and ours == theirs else ["component.yml installs Rust in another way"]
    if component.count("        if: steps.rust.outputs.version\n") != 2:
        problems.append("component.yml installs Rust for every component")
    read = commands(component, "Read the Rust version of the SDK")
    version = re.search(r"^RUST_VERSION := (\S+)$", TOOLCHAIN.read_text(), re.M)[1]
    for part, source, toolchain, expected in (
            (PARTS[0], "main.c", TOOLCHAIN.read_text(), (0, "")),
            (PARTS[0], "main.rs", TOOLCHAIN.read_text(), (0, f"version={version}\n")),
            (PARTS[1], "main.c", TOOLCHAIN.read_text(), (0, f"version={version}\n")),
            (PARTS[0], "main.rs", "RUST_VERSION := new\n", (1, ""))):
        with tempfile.TemporaryDirectory() as directory:
            top = Path(directory)
            (top / "sdk").mkdir()
            (top / "sdk/toolchain.mk").write_text(toolchain)
            (top / source).touch()
            (top / "output").touch()
            result = subprocess.run(["bash", "-c", f"runuser() {{ :; }}\n{read}"], cwd=top,
                                    env={"PATH": "/usr/bin:/bin", "GITHUB_OUTPUT": "output",
                                         "PART": part},
                                    capture_output=True, text=True)
            found = result.returncode, (top / "output").read_text()
            if found != expected:
                problems.append(f"the Rust version for {source} in {part} is {found}, not {expected}: "
                                f"{result.stderr}")
    return problems


def part_problems(component):
    """Every component has the job PARTS[0], and slopcc one for each of its system- targets."""
    problems = []
    lists = [json.loads(text) for text in re.findall(r"'(\[\".*\"\])'", component)]
    if lists != [PARTS, PARTS[:1]] or \
            "fromJSON(github.event.repository.name == 'slopcc'\n" not in component:
        problems.append(f"component.yml has the jobs {lists}")
    for step, start in (("make check", "check"), ("make run-tests", "check"),
                        ("make release", "check"), ("make ${{ matrix.part }}", "system-")):
        if f"      - name: {step}\n        if: startsWith(matrix.part, '{start}')\n" \
                not in component:
            problems.append(f"component.yml runs {step} in the wrong job")
    return problems


def check(ci, component, release):
    problems = retry_problems("ci.yml", ci) + retry_problems("component.yml", component) \
        + rust_problems(ci, component) + part_problems(component)
    for name, text in (("ci.yml", ci), ("component.yml", component)):
        if not re.search(r"^ +groupadd slopextra\n +useradd -m -U -G slopextra ", text, re.M):
            problems.append(f"{name}: the user has no second group, which passwd-test needs")
    for key in ("image", "ARCH_SNAPSHOT"):
        ours, theirs = values(ci, key), values(component, key)
        if len(ours) != 1 or ours != theirs:
            problems.append(f"{key}: ci.yml has {ours}, component.yml {theirs}")
    code = re.sub(r"^ *#.*$", "", component, flags=re.M)
    if re.findall(r"^ *permissions:.*\n((?: +\S.*\n)*)", code, re.M) != ["  contents: read\n"]:
        problems.append("component.yml may do more than read the repository")
    if "secrets" in code or "github.token" in code:
        problems.append("component.yml uses a secret")
    kept = re.search(r"^      - name: Keep the SDK archive\n"
                     r"        if: github\.event_name == 'push' && matrix\.target == 'check'"
                     r" && matrix\.user != 'root'\n        uses: .*\n        with:\n"
                     r" +name: sdk\n +path: \S+ \S+ \S+/(slopinux-sdk-\*\.tar\.gz)\n", ci, re.M)
    if not kept or "--name sdk --dir sdk" not in release or \
            'file="slopinux-$GITHUB_REF_NAME.tar.gz"' not in release:
        problems.append("sdk-release.yml does not publish the archive that ci.yml keeps")
    steps = re.sub(r"^ *#.*$|\\\n", "", release.partition("\n    steps:\n")[2], flags=re.M)
    if steps.split() != RELEASE.split():
        problems.append("the steps of sdk-release.yml are not the reviewed ones")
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
        (0, "-U -G slopextra ", "-U ", "no second group"),
        (1, "-U -G slopextra ", "-U ", "no second group"),
        (1, "contents: read", "contents: write", "may do more"),
        (1, "contents: read\n", "contents: read\n  packages: write\n", "may do more"),
        (1, "  test:\n", "  test:\n    permissions:\n      contents: write\n", "may do more"),
        (1, "make run-tests\n", "echo ${{ secrets.KEY }}\n", "uses a secret"),
        (0, "name: sdk\n", "name: kit\n", "does not publish"),
        (2, "--name sdk ", "--name kit ", "does not publish"),
        (0, "install -Syy", "pacman -Syy", "without install()"),
        (1, "install -Suu", "pacman -Suu", "without install()"),
        (0, "install -Suu", "timeout 60 pacman -Suu", "without install()"),
        (1, "install -Suu", "pacman --noconfirm -Suu", "without install()"),
        (1, "pacman -Q gcc", "pacman -Q gcc && /usr/bin/pacman \\\n -S gcc", "without install()"),
        (1, "&& return\n", "|| return\n", "install() with"),
        (0, "--component clippy", "--component rustfmt", "Rust in another way"),
        (1, "--component clippy", "--component rustfmt", "Rust in another way"),
        (1, "        if: steps.rust.outputs.version\n", "", "Rust for every component"),
        (1, "sdk/toolchain.mk)", "sdk/sdk.mk)", "the Rust version for main.rs"),
        (1, "-name '*.rs'", "-name '*.c'", "the Rust version for main.c"),
        (1, '"$PART" != system-* && ', "", "the Rust version for main.c in system-check"),
        (1, ', "system-stage2"', "", "has the jobs"),
        (1, "name == 'slopcc'\n", "name != 'slopcc'\n", "has the jobs"),
        (1, "startsWith(matrix.part, 'system-')", "false", "in the wrong job"),
        (0, "github.event_name == 'push' && matrix.target", "matrix.target", "does not publish"),
        (0, "== 'check' && matrix.user != 'root'", "== 'check'", "does not publish"),
        (2, "--workflow ci.yml ", "", "not the reviewed ones"),
        (2, "--event push ", "", "not the reviewed ones"),
        (2, "--branch main ", "", "not the reviewed ones"),
        (2, '--commit "$commit" ', "", "not the reviewed ones"),
        (2, "--status success ", "", "not the reviewed ones"),
        (2, '[[ -n "$run" ]]', "true", "not the reviewed ones"),
        (2, "exit 1; }\n          gh run", "}\n          gh run", "not the reviewed ones"),
        (2, '[[ "$(ls)" == "$file" ]]', "true", "not the reviewed ones"),
        (2, 'expected $file, CI made $(ls)" >&2; exit 1; }', '" >&2; }', "not the reviewed ones"),
        (2, "commits/$GITHUB_REF_NAME", "commits/main", "not the reviewed ones"),
        (2, '"$file" --verify-tag', "* --verify-tag", "not the reviewed ones"),
        (2, "          sum=", '          gzip -d "$file"\n          sum=', "not the reviewed ones"),
        (2, "--verify-tag ", "", "not the reviewed ones"),
        (2, "^sdk-[1-9][0-9]{0,8}$", "^sdk-", "not the reviewed ones"),
        (2, "    steps:\n", "    steps:\n      - run: echo\n", "not the reviewed ones"),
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
