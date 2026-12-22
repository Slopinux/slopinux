#!/usr/bin/env python3
"""Check the model credit on every commit introduced by a pull request."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

# Keep in sync with AGENTS.md. OpenCode has also been used to run DeepSeek.
FAMILIES = {
    "GPT/Codex": (r"\b(?:gpt|codex)\b", {"openai.com"}),
    "Claude": (r"\bclaude\b", {"anthropic.com"}),
    "DeepSeek": (r"\bdeepseek\b", {"deepseek.com", "opencode.ai"}),
    "Gemini": (r"\bgemini\b", {"google.com"}),
}
KEY = re.compile(r"^co-authored-by\s*:", re.I)
CREDIT = re.compile(r"([^<>]+?)\s+<([^<>@\s]+)@([^<>@\s]+\.[^<>@\s]+)>")
MAIN = "refs/remotes/origin/main"
NO_TRAILER = "missing model trailer, see AGENTS.md section 6"


def check(message):
    # Git decides whether a line belongs to the final trailer block. A quoted
    # example in the body or a subject alone cannot satisfy the requirement.
    # A "---" line is ordinary text in a commit, not the start of a patch.
    trailers = subprocess.check_output(
        ["git", "interpret-trailers", "--parse", "--no-divider"], input=message, text=True)
    block = re.split(r"\n[ \t]*\n", message.rstrip())[-1]
    declared = sum(bool(re.match(r"^co-authored-by\b", line, re.I))
                   for line in block.splitlines())
    parsed = sum(bool(KEY.match(line)) for line in trailers.splitlines())
    if declared > parsed:
        return "malformed Co-Authored-By in final block"
    if not parsed:
        return NO_TRAILER
    models = set()
    for line in trailers.splitlines():
        if not KEY.match(line):
            continue
        match = CREDIT.fullmatch(line.split(":", 1)[1].strip())
        if not match:
            return "malformed Co-Authored-By (expected Name <address@domain>)"
        name, local, domain = match.groups()
        families = [key for key, (pattern, _) in FAMILIES.items()
                    if re.search(pattern, name, re.I)]
        if not families:
            if local.lower() == "noreply" and any(
                    domain.lower() in domains for _, domains in FAMILIES.values()):
                return "unrecognised model using a reserved agent address"
            continue  # An additional human co-author.
        if len(families) != 1:
            return "contradictory model families in one trailer"
        family = families[0]
        if local.lower() != "noreply" or domain.lower() not in FAMILIES[family][1]:
            return f"wrong address for {family}, expected noreply@ followed by " + (
                " or ".join(sorted(FAMILIES[family][1])))
        models.add((" ".join(name.lower().split()), domain.lower()))
    if not models:
        return "missing model trailer, only other co-authors are credited"
    if len(models) > 1:
        return "conflicting model credits"
    return None


def is_automatic_merge(sha, parents):
    """Say whether a merge is exactly what Git makes of its two parents.

    Such a commit holds no work of its own. Git repeats the merge in an empty
    repository that borrows the objects, so that no local configuration, merge
    driver or .gitattributes file can settle a conflict. Any error means no.
    """
    if len(parents) != 2:
        return False
    objects = subprocess.check_output(
        ["git", "rev-parse", "--path-format=absolute", "--git-path", "objects"],
        text=True).rstrip("\n")
    env = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
    env.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1", GIT_ATTR_NOSYSTEM="1")
    with tempfile.TemporaryDirectory() as scratch:
        def git(*args):
            return subprocess.run(
                ["git", "--git-dir", scratch, "-c", "core.attributesFile=" + os.devnull, *args],
                env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)

        if git("init", "-q", "--bare", "--template=").returncode:
            return False
        Path(scratch, "objects/info/alternates").write_text(objects + "\n")
        tree = git("rev-parse", "--verify", sha + "^{tree}")
        # Exit status 1 is a conflict; a Git without --write-tree also fails.
        merged = git("merge-tree", "--write-tree", "--no-messages", *parents)
        return (tree.returncode == 0 and merged.returncode == 0
                and merged.stdout == tree.stdout)


def main(base, head):
    shallow = subprocess.check_output(["git", "rev-parse", "--is-shallow-repository"])
    if shallow.strip() != b"false":
        sys.exit("attribution: full Git history required")
    # Resolve each endpoint separately so a typo cannot turn into a different range.
    def commit(ref):
        return subprocess.check_output(
            ["git", "rev-parse", "--verify", "--end-of-options", ref + "^{commit}"],
            text=True).strip()

    base, head = commit(base), commit(head)
    try:
        merged = commit(MAIN)
    except subprocess.CalledProcessError:
        sys.exit("attribution: origin/main is not available, fetch it first")
    # A stacked PR can bring in newer commits of main that its base lacks.
    commits = subprocess.check_output(
        ["git", "rev-list", "--reverse", "--parents", head, "--not", base, merged],
        text=True).splitlines()
    failures = 0
    for line in commits:
        sha, *parents = line.split()
        message = subprocess.check_output(["git", "show", "-s", "--format=%B", sha],
                                          encoding="utf-8", errors="replace")
        problem = check(message)
        if problem == NO_TRAILER and len(parents) > 1:
            if is_automatic_merge(sha, parents):
                continue
            problem = "missing model trailer on a merge that is not Git's automatic result"
        if problem:
            # Keep untrusted commit text out of Actions workflow commands.
            print(f"attribution: {sha[:12]}: {problem}")
            failures += 1
    print(f"attribution: {len(commits)} commits checked, {failures} failed")
    return int(bool(failures))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: check-attribution.py BASE HEAD")
    try:
        sys.exit(main(*sys.argv[1:]))
    except subprocess.CalledProcessError:
        sys.exit("attribution: Git could not read the commit range or trailers")
