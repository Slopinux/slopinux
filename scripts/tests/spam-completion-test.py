"""Stage 8 #12 part 6 (D-137): `spam completion` through the real `spam`, invoked
only by the BUILD-confined spam-core runner. Installed package, profile and
repository names come from a real state; completion works while another
process holds the state lock, creates and changes nothing (also for a missing
state), gives no names for an unsafe state, and refuses a missing word.
Every path is under BUILD/test/spam-core.
"""
import fcntl
import json
import shutil
import subprocess
from runpy import run_path


def test(c):
    key, package, metadata = c["key"], c["package"], c["metadata"]
    state = c["scratch"] / "completion-state"
    if state.exists():
        shutil.rmtree(state)

    def spam(*args, status=0):
        return c["invoke"](list(args), add_root=False, status=status)

    def complete(*words, root=state):
        result = spam("completion", "--root", root, *words)
        assert result.stderr == b"", result.stderr
        return result.stdout.decode().split("\n")[:-1] if result.stdout else []

    def expect(words, want, root=state):
        """`spam completion --root ROOT WORDS...` prints exactly `want`."""
        got = complete(*words, root=root)
        assert got == want, f"spam completion {' '.join(map(str, words))!r}: got {got!r}, want {want!r}"

    spam("install", package("alpha"), "--key", key, "--root", state)
    spam("install", package("alpine"), "--key", key, "--root", state)
    spam("install", package("beta"), "--key", key, "--root", state)
    spam("profile", "create", "work", "--root", state)
    expect(("remove", ""), ["alpha", "alpine", "beta"])
    expect(("info", "alp"), ["alpha", "alpine"])
    expect(("remove", "alpha", ""), [])
    expect(("in",), ["info", "install"])
    expect(("--profile", ""), ["default", "work"])
    expect(("--profile", "work", "remove", ""), [])
    expect(("profile", "remove", "w"), ["work"])
    expect(("profile", "remove", ""), ["work"])  # default cannot be removed
    expect(("install", "--with-"), ["--with-optional"])

    # The state is neither changed nor locked: with the lock held elsewhere
    # (spam itself then reports busy) completion still answers.
    before = metadata(state)
    with open(state / ".lock", "rb+") as held:
        fcntl.flock(held, fcntl.LOCK_EX | fcntl.LOCK_NB)
        busy = spam("list", "--json", "--root", state, status=1)
        assert json.loads(busy.stderr)["error"]["code"] == "busy", busy.stderr
        expect(("remove", ""), ["alpha", "alpine", "beta"])
        expect(("--profile", ""), ["default", "work"])
    assert metadata(state) == before, "spam completion changed the state"

    # A missing state is not created.
    missing = c["scratch"] / "completion-missing"
    expect(("remove", ""), [], root=missing)
    expect(("--profile", ""), ["default"], root=missing)
    expect(("profile", "remove", ""), [], root=missing)
    expect(("repo", "remove", ""), [], root=missing)
    assert not missing.exists(), f"spam completion created {missing}"

    # An unsafe state root gives no names (and no message on the terminal). Its
    # mode is put back as spam made it: 0700 for an ordinary user, 0755 for root
    # (--root without --user is then the system scope, D-093).
    mode = state.stat().st_mode & 0o7777
    state.chmod(0o777)
    try:
        expect(("remove", ""), [])
    finally:
        state.chmod(mode)
    expect(("remove", ""), ["alpha", "alpine", "beta"])

    # Repository names come from the scope's repository list.
    pub = run_path(str(c["root"] / "scripts/tests/spam-publish-test.py"))["Pub"](c)
    directory = pub.base / "completion-repo"
    digest = pub.create(directory, name="extras")
    spam("repo", "add", "extras", directory, "--root-sha256", digest, "--json", "--root", state)
    expect(("repo", "remove", ""), ["extras"])
    expect(("update", "ex"), ["extras"])
    expect(("repo", "set-mirrors", "x"), [])

    # A missing word is a usage error; no state is involved.
    result = subprocess.run([c["cli"], "completion"], capture_output=True, timeout=30, cwd=c["scratch"])
    assert result.returncode == 2 and b"usage: spam completion WORD" in result.stderr, result
    c["matrix"].append("completion: names from a real state, lockless, nothing created or changed")
