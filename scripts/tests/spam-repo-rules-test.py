"""Stage 8 #9 part 2 review round 1 (D-114), invoked by spam-repo-test.py inside the
BUILD-confined spam-core runner, through the real `spam`: first-repository-wins
against `provides`, damaged and foreign state and cache entries, the candidate
bound, the cache re-check, dependency-level selection, the manifest comparison,
terminal-safe output, re-adding a removed repository, a database written by the
previous release (format 3), the list's binding to its state files, and
disjoint architecture variants of one version (PR #109's rule).
"""
import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path

DAY = 86400
# Characters that must never reach a terminal raw (D-114 "Terminal-safe output"):
# bidi override, zero-width space, line and paragraph separators, BOM.
UNSAFE = ["‮", "​", " ", " ", "﻿"]


def repo(s, label, packages, **kw):
    d = s.base / f"r-{label}"
    if d.exists():
        shutil.rmtree(d)
    roots = s.publish(d, label, roots=[s.root()], packages=packages, **kw)
    return d, roots["1"]


def add(s, state, name, directory, digest, status=0):
    return s.spam(state, "repo", "add", name, directory, "--root-sha256", digest, status=status)


def human(s, state, *args, status=0):
    r = s.c["invoke"]([*args, "--root", state], add_root=False, status=status)
    return r.stdout.decode(), r.stderr.decode()


def no_internal(error):
    """No Rust debug form of an internal error reaches the user."""
    assert "Io(" not in error["message"] and "Invalid(" not in error["message"], error


def provides_rule(s):
    """D-091 decision 7: the first repository that has a name wins entirely, and
    `provides` never counts for that; a later repository's capability must not
    stand in for an earlier repository's package (review round 1, item 1)."""
    a_lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="A greet")
    a_hello = s.archive("hello", "1.0.0", dependency="libgreet;libfoo", description="A hello")
    a_strict = s.archive("strict", "1.0.0", path="bin/strict", dependency="libgreet@>=2.0.0;libfoo")
    b_foo = s.archive("libfoo", "9.0.0", path="lib/foo", provides="libgreet@9.0.0;virtcap@1.0.0",
                      description="B foo")
    b_lib = s.archive("libgreet", "9.0.0", path="lib/greet", description="B greet")
    b_hello2 = s.archive("hello2", "1.0.0", path="bin/hello2", dependency="libgreet")
    b_virt = s.archive("virtuser", "1.0.0", path="bin/virtuser", dependency="virtcap")
    b_virt2 = s.archive("virtuser2", "1.0.0", path="bin/virtuser2", dependency="libfoo;virtcap")
    a = repo(s, "pa", [(a_lib, "p/libgreet.slpkg"), (a_hello, "p/hello.slpkg"), (a_strict, "p/strict.slpkg")])
    b = repo(s, "pb", [(b_foo, "p/libfoo.slpkg"), (b_lib, "p/libgreet.slpkg"), (b_hello2, "p/hello2.slpkg"),
                       (b_virt, "p/virtuser.slpkg"), (b_virt2, "p/virtuser2.slpkg")])

    def both(label):
        st = s.state(label)
        add(s, st, "pa", *a)
        add(s, st, "pb", *b)
        return st
    # 1. The dependency route: A's libgreet, never B's capability.
    st = both("provides-dep")
    s.value(st, "install", "hello")
    got = s.names(st)
    assert got == {("hello", "1.0.0"), ("libgreet", "1.0.0"), ("libfoo", "9.0.0")}, sorted(got)
    assert s.value(st, "info", "libgreet")["repository"] == "pa"
    # 2. A requested name: A's package.
    st = both("provides-root")
    s.value(st, "install", "libgreet")
    assert s.names(st) == {("libgreet", "1.0.0")} and s.value(st, "info", "libgreet")["repository"] == "pa"
    # 3. An installed package that only provides the name does not satisfy a
    # requirement on a name a repository lists as a package (open question A,
    # conservative reading (a)): A's libgreet is installed beside it.
    st = both("provides-installed")
    s.value(st, "install", "libfoo")
    s.value(st, "install", "hello")
    assert s.names(st) == {("hello", "1.0.0"), ("libgreet", "1.0.0"), ("libfoo", "9.0.0")}, sorted(s.names(st))
    # 4. The winner's versions do not satisfy the constraint: refused, never the provider.
    st = both("provides-constraint")
    before = s.snapshot(st)
    error = s.error(st, "install", "strict")
    assert error["code"] == "dependency" and "libgreet" in error["message"], error
    assert s.snapshot(st) == before
    # 5. The winning repository is unavailable: refused naming it, even when an
    # installed package provides the name.
    st = both("provides-unavailable")
    s.value(st, "install", "libfoo")
    s.publish(a[0], "pa", packages=[(a_lib, "p/libgreet.slpkg"), (a_hello, "p/hello.slpkg"),
                                    (a_strict, "p/strict.slpkg")], version=2, signers=([9], [4], [5]))
    s.error(st, "update")
    before = s.snapshot(st / "profiles")
    error = s.error(st, "install", "hello2")
    assert error["code"] == "unavailable" and "repository pa is unavailable" in error["message"], error
    assert s.snapshot(st / "profiles") == before
    s.publish(a[0], "pa", packages=[(a_lib, "p/libgreet.slpkg"), (a_hello, "p/hello.slpkg"),
                                    (a_strict, "p/strict.slpkg")], version=3)
    s.value(st, "update")
    # 6. A capability no repository lists as a package (open question 9):
    # unchanged, never looked up; satisfied by a candidate that provides it.
    st = both("provides-capability")
    assert s.error(st, "install", "virtuser")["code"] == "dependency"
    s.value(st, "install", "virtuser2")
    assert ("libfoo", "9.0.0") in s.names(st)
    # 7. Local archives (`--with`) keep the resolver's rule: a provider counts.
    st = both("provides-local")
    local = s.archive("localapp", "1.0.0", path="bin/localapp", dependency="libgreet")
    s.value(st, "install", local, "--with", b_foo, "--key", s.c["key"])
    assert s.names(st) == {("localapp", "1.0.0"), ("libfoo", "9.0.0")}, sorted(s.names(st))

    other = s.archive("other")
    s.value(st, "install", other, "--key", s.c["key"])
    assert s.value(st, "remove", "other")["changed"]
    assert s.value(st, "check")["ok"]


def remove_unrelated(s):
    # A new claim or unreadable second repository cannot retroactively
    # invalidate capuser's existing, unrelated provider binding.
    user = s.archive("capuser", dependency="vcap")
    provider = s.archive("capone", provides="vcap@1.0.0")
    packages = [(user, "p/user"), (provider, "p/provider")]
    first = repo(s, "existing", packages)
    second = repo(s, "unrelated", [])
    st = s.state("remove-unrelated")
    add(s, st, "existing", *first)
    add(s, st, "unrelated", *second)
    s.value(st, "install", "capone")
    s.value(st, "install", "capuser")
    for name in ("zed", "zed2"):
        s.value(st, "install", s.archive(name), "--key", s.c["key"])
    entry = listing(st)["repositories"][1]
    path = st / "repositories" / (entry["state"] + ".json")
    # Preserve the scope's owner and mode (0644 as root, 0600 as a user).
    saved = st / "missing-repository-state"
    path.rename(saved)
    try:
        assert s.value(st, "remove", "zed2")["changed"]
    finally:
        saved.rename(path)
    s.publish(first[0], "existing", packages=packages + [(s.archive("vcap"), "p/vcap")], version=2)
    s.value(st, "update")
    assert s.value(st, "check")["ok"]
    s.value(st, "remove", "zed", "--dry-run")
    # A broken repository list is needed only for a potentially affected edge.
    repo_list = st / "repositories/list.json"
    original = repo_list.read_bytes()
    repo_list.write_bytes(b"not JSON")
    assert s.value(st, "remove", "zed")["changed"]
    error = s.error(st, "remove", "capone")
    assert error["code"] == "invalid" and "repository list is damaged" in error["message"], error
    repo_list.write_bytes(original)
    assert s.value(st, "check")["ok"]


def remove_claimed_name(s):
    """Issue #180 (owner decision 2026-12-16): "still needed" for `spam remove`
    uses install's claimed-name rule: a requirement on a name a repository lists
    as a package is satisfied only by a package of that name, never by another
    package's `provides`. Before the fix the general dependency graph accepted
    the provider and removed foo while xuser still required it. A capability no
    repository lists as a package keeps the plain rule."""
    foo = s.archive("foo", "1.0.0", path="bin/foo")
    xuser = s.archive("xuser", "1.0.0", path="bin/xuser", dependency="foo@<2.0.0")
    prov = s.archive("fooprov", "1.0.0", path="bin/fooprov", provides="foo@1.5.0")
    d = repo(s, "rmneed", [(foo, "p/foo.slpkg"), (xuser, "p/xuser.slpkg"), (prov, "p/fooprov.slpkg")])
    st = s.state("remove-claimed")
    add(s, st, "rmneed", *d)
    s.value(st, "install", "xuser")
    s.value(st, "install", "fooprov")
    installed = {("foo", "1.0.0"), ("xuser", "1.0.0"), ("fooprov", "1.0.0")}
    assert s.names(st) == installed, s.names(st)
    before = s.snapshot(st)
    for args in (["remove", "foo@1.0.0"], ["remove", "foo@1.0.0", "--dry-run"]):
        error = s.error(st, *args)
        assert error["code"] == "dependency", (args, error)
        assert "xuser@1.0.0 requires foo@<2.0.0" in error["message"], (args, error)
        no_internal(error)
        assert s.snapshot(st) == before, args
    assert s.names(st) == installed
    # With the real package present the provider is not needed: it can go.
    assert s.value(st, "remove", "fooprov")["changed"]
    assert s.names(st) == {("foo", "1.0.0"), ("xuser", "1.0.0")}, s.names(st)
    s.value(st, "remove", "xuser")
    s.value(st, "remove", "foo")
    assert s.names(st) == set()
    # A capability no repository lists as a package keeps the plain rule: one of
    # two installed providers can be removed while the other still provides it.
    cap_user = s.archive("capuser", "1.0.0", path="bin/capuser", dependency="vcap@>=1.0.0")
    cap1 = s.archive("capone", "1.0.0", path="bin/capone", provides="vcap@1.0.0")
    cap2 = s.archive("captwo", "1.0.0", path="bin/captwo", provides="vcap@1.0.0")
    d2 = repo(s, "rmcap", [(cap_user, "p/capuser.slpkg"), (cap1, "p/capone.slpkg"), (cap2, "p/captwo.slpkg")])
    st2 = s.state("remove-capability")
    add(s, st2, "rmcap", *d2)
    s.value(st2, "install", "capone")
    s.value(st2, "install", "captwo")
    s.value(st2, "install", "capuser")
    assert s.names(st2) == {("capuser", "1.0.0"), ("capone", "1.0.0"), ("captwo", "1.0.0")}, s.names(st2)
    s.value(st2, "remove", "capone")
    assert s.names(st2) == {("capuser", "1.0.0"), ("captwo", "1.0.0")}, s.names(st2)
    assert s.value(st2, "check")["ok"]


def dependency_rules(s):
    """First-repository-wins and blocking at the dependency level, through the CLI."""
    a_lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    a_hello = s.archive("hello", "1.0.0", dependency="libgreet")
    b_lib = s.archive("libgreet", "2.0.0", path="lib/greet")
    a = repo(s, "da", [(a_lib, "p/libgreet.slpkg"), (a_hello, "p/hello.slpkg")])
    b = repo(s, "db", [(b_lib, "p/libgreet.slpkg")])
    st = s.state("dep-first")
    add(s, st, "da", *a)
    add(s, st, "db", *b)
    s.value(st, "install", "hello")
    assert s.names(st) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}, s.names(st)
    assert s.value(st, "info", "libgreet")["repository"] == "da"
    # The dependency's winning repository is unavailable: no fall-through.
    u_lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    v_hello = s.archive("hello", "1.0.0", dependency="libgreet")
    v_lib = s.archive("libgreet", "2.0.0", path="lib/greet")
    u = repo(s, "ua", [(u_lib, "p/libgreet.slpkg")])
    v = repo(s, "ub", [(v_hello, "p/hello.slpkg"), (v_lib, "p/libgreet.slpkg")])
    st = s.state("dep-unavailable")
    add(s, st, "ua", *u)
    add(s, st, "ub", *v)
    s.publish(u[0], "ua", packages=[], version=2, signers=([9], [4], [5]))
    s.error(st, "update")
    before = s.snapshot(st)
    error = s.error(st, "install", "hello")
    assert error["code"] == "unavailable" and "repository ua is unavailable" in error["message"], error
    assert s.snapshot(st) == before


def manifest_mismatch(s):
    """A correctly signed archive whose own metadata differs from its signed entry
    in one compared field is refused (`check_package`), for every field."""
    dep = s.archive("mm-dep", "1.0.0", path="lib/mm-dep")
    cases = [
        ("description", s.archive("mm-description", "1.0.0", path="bin/a"), {"description": "Another text"}),
        ("architecture", s.archive("mm-architecture", "1.0.0", path="bin/b"), {"architecture": ["x86_64", "aarch64"]}),
        ("runtime", s.archive("mm-runtime", "1.0.0", path="bin/c", dependency="mm-dep"), {"runtime": []}),
        ("build", s.archive("mm-build", "1.0.0", path="bin/d"), {"build": ["mm-dep"]}),
        ("optional", s.archive("mm-optional", "1.0.0", path="bin/e"), {"optional": ["mm-dep"]}),
        ("provides", s.archive("mm-provides", "1.0.0", path="bin/f"), {"provides": ["capx@1.0.0"]}),
        ("conflicts", s.archive("mm-conflicts", "1.0.0", path="bin/g"), {"conflicts": ["nothing@<1.0.0"]}),
        ("name", s.archive("mm-realname", "1.0.0", path="bin/h"), {"name": "mm-name"}),
        ("version", s.archive("mm-version", "1.0.0", path="bin/i"), {"version": "1.0.1"}),
    ]
    entries = [(dep, "p/mm-dep.slpkg")] + [(a, f"p/{f}.slpkg", {"override": o}) for f, a, o in cases]
    d = repo(s, "mm", entries)
    st = s.state("mismatch")
    add(s, st, "mm", *d)
    for field, _, override in cases:
        name = override.get("name", f"mm-{field}")
        before = s.snapshot(st)
        error = s.error(st, "install", name)
        assert error["code"] == "untrusted" and "differs from the signed metadata" in error["message"], (field, error)
        assert s.snapshot(st) == before, field
    s.value(st, "install", "mm-dep")


def cache_rules(s):
    """The cache re-check compares length and SHA-256, not only the signature:
    another archive by the same publisher with the same signed metadata, placed
    under the legitimate name, is refused (item 5); a symbolic link, a hard link
    or a group/other-writable file in the cache is refused as untrusted and left
    in place (item 3)."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    d = repo(s, "cache", [(lib, "p/libgreet.slpkg")])
    good = lib.read_bytes()
    st = s.state("cache-rules")
    add(s, st, "cache", *d)
    s.value(st, "install", "libgreet")
    (cached,) = list((st / "cache").iterdir())
    assert cached.read_bytes() == good
    s.value(st, "remove", "libgreet")
    other = s.archive("libgreet", "1.0.0", path="lib/other", description="Greeting library")
    assert other.read_bytes() != good
    # Owners' answer (2026-12-07): a cached archive that fails its check is
    # deleted and fetched again; the fetched copy is verified as always. A dry
    # run changes nothing (it reads the repository's copy instead).
    for label, content in [("another archive", other.read_bytes()), ("a longer file", good + b"x"),
                           ("a shorter file", good[:-1])]:
        cached.write_bytes(content)
        dry = s.value(st, "install", "libgreet", "--dry-run")
        assert dry["dry_run"] and cached.read_bytes() == content, label
        s.value(st, "install", "libgreet")
        assert cached.read_bytes() == good, label
        assert s.names(st) == {("libgreet", "1.0.0")}, label
        s.value(st, "remove", "libgreet")
    # The repository's copy fails too: the ordinary verification failure, once.
    served = d[0] / "p/libgreet.slpkg"
    cached.write_bytes(other.read_bytes())
    served.write_bytes(other.read_bytes())
    before = s.snapshot(st / "profiles")
    error = s.error(st, "install", "libgreet")
    assert error["code"] == "untrusted" and "nothing was installed" in error["message"], error
    assert s.snapshot(st / "profiles") == before and not cached.exists()
    served.write_bytes(good)
    s.value(st, "install", "libgreet")
    assert cached.read_bytes() == good
    s.value(st, "remove", "libgreet")
    outside = s.base / "cache-outside.slpkg"
    outside.write_bytes(good)
    variants = [("a symbolic link", lambda: cached.symlink_to(outside)),
                ("a hard link", lambda: os.link(outside, cached)),
                ("a group/other-writable file", lambda: (cached.write_bytes(good), cached.chmod(0o666)))]
    for what, make in variants:
        cached.unlink()
        make()
        error = s.error(st, "install", "libgreet")
        assert error["code"] == "untrusted" and "left in place" in error["message"], (what, error)
        no_internal(error)
        assert cached.exists() or cached.is_symlink(), what
        assert outside.read_bytes() == good
        checked = s.error(st, "check")
        assert checked["code"] == "modified" and "cache" in checked["message"], (what, checked)
    cached.unlink()
    s.value(st, "install", "libgreet")
    assert s.value(st, "check")["ok"]


def damaged_states(s):
    """A trusted-state file that is missing, a symbolic link or does not match the
    list (item 3, suspicion a): that repository is damaged; like one never
    updated it blocks every name after it; `repo list` shows it, `search` skips
    it, `repo remove` works, `check` names it; no internal error text."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    tool = s.archive("tool", "1.0.0", path="bin/tool", description="A tool")
    first = repo(s, "dmg", [(lib, "p/libgreet.slpkg")])
    second = repo(s, "okr", [(tool, "p/tool.slpkg")])
    base = s.state("damaged-base")
    add(s, base, "dmg", *first)
    add(s, base, "okr", *second)
    # The repository's own older state, kept aside: a successful update deletes
    # it (owners' answer of 2026-12-07).
    listed = json.loads((base / "repositories/list.json").read_text())["repositories"]
    older = (base / "repositories" / f"{listed[0]['state']}.json").read_bytes()
    s.publish(first[0], "dmg", packages=[(lib, "p/libgreet.slpkg")], version=2)
    s.value(base, "update", "dmg")
    listed = json.loads((base / "repositories/list.json").read_text())["repositories"]
    named = base / "repositories" / f"{listed[0]['state']}.json"
    assert s.value(base, "repo", "list")[0]["versions"]["targets"] == 2 and named.read_bytes() != older
    copy = s.base / "damaged-copy"

    def variant(label, damage):
        st = s.state(f"damaged-{label}")
        shutil.copytree(base, st, symlinks=True)
        state_file = st / "repositories" / named.name
        damage(state_file, st)
        rows = s.value(st, "repo", "list")
        assert rows[0]["status"] == "damaged" and named.name in rows[0]["message"], (label, rows)
        assert rows[1]["status"] == "ok", (label, rows)
        found = s.value(st, "search", "tool")
        assert [r["name"] for r in found["results"]] == ["tool"], (label, found)
        assert found["skipped"][0]["repository"] == "dmg" and found["skipped"][0]["reason"] == "state", (label, found)
        for args in (["install", "tool"], ["info", "tool"]):
            error = s.error(st, *args)
            assert error["code"] == "unavailable" and "repository dmg is unavailable" in error["message"], (label, error)
            no_internal(error)
        error = s.error(st, "check")
        assert error["code"] == "invalid" and "dmg" in error["message"] and named.name in error["message"], (label, error)
        no_internal(error)
        error = s.error(st, "update")
        assert error["code"] == "repository" and "dmg" in error["message"], (label, error)
        assert s.value(st, "repo", "list")[1]["last_update"] == "ok"
        removed = s.value(st, "repo", "remove", "dmg")
        # A damaged state protects nothing and is not retained.
        assert removed["changed"] and removed["retained"] is False, removed
        assert json.loads((st / "repositories/list.json").read_text())["retained"] == []
        if state_file.is_symlink():
            # No longer named, a foreign entry under a state's name is reported.
            error = s.error(st, "check")
            assert error["code"] == "modified" and state_file.name in error["message"], error
            state_file.unlink()
        s.value(st, "install", "tool")
        assert ("tool", "1.0.0") in s.names(st) and s.value(st, "check")["ok"]
    variant("missing", lambda f, st: f.unlink())
    copy.write_bytes(named.read_bytes())
    variant("symlink", lambda f, st: (f.unlink(), f.symlink_to(copy)))
    # An older retained state of the same repository copied over the named file:
    # the list records each state's SHA-256, so this is detected (suspicion a).
    variant("replaced", lambda f, st: f.write_bytes(older))
    variant("garbage", lambda f, st: f.write_bytes(b"{}"))
    # Leftovers that are not plain files are never removed by check.
    st = s.state("damaged-tmp")
    shutil.copytree(base, st, symlinks=True)
    victim = s.base / "victim"
    victim.write_text("keep")
    link = st / "repositories" / (".tmp-" + "a" * 32)
    link.symlink_to(victim)
    error = s.error(st, "check")
    assert error["code"] == "modified" and ".tmp-" in error["message"], error
    no_internal(error)
    assert link.is_symlink() and victim.read_text() == "keep"
    link.unlink()
    (st / "cache").mkdir(mode=0o755 if s.c["ROOT"] else 0o700, exist_ok=True)
    directory = st / "cache" / (".tmp-" + "b" * 32)
    directory.mkdir()
    error = s.error(st, "check")
    assert error["code"] == "modified" and ".tmp-" in error["message"], error
    no_internal(error)
    directory.rmdir()
    plain = st / "cache" / (".tmp-" + "c" * 32)
    plain.write_bytes(b"partial")
    plain.chmod(0o644 if s.c["ROOT"] else 0o600)
    checked = s.value(st, "check")
    assert checked["ok"] and checked["removed"] == [f"cache/{plain.name}"] and checked["repaired"] == [], checked
    assert not plain.exists()
    plain.write_bytes(b"partial")
    plain.chmod(0o644 if s.c["ROOT"] else 0o600)
    out, _ = human(s, st, "check")
    assert f"removed interrupted writes: cache/{plain.name}" in out and "executable links" not in out, out


def limits(s):
    """One bound for installed versions plus repository entries (item 4): 512."""
    archives = [(s.archive("many", f"1.0.{i}", path="bin/many"), f"p/many-{i}.slpkg") for i in range(513)]
    full = repo(s, "lim513", archives)
    exact = repo(s, "lim512", archives[:512])
    fewer = repo(s, "lim511", archives[:511])
    message = "more than 512 candidate packages"
    st = s.state("limit-513")
    add(s, st, "lim513", *full)
    error = s.error(st, "install", "many")
    assert error["code"] == "invalid" and message in error["message"], error
    st = s.state("limit-512")
    add(s, st, "lim512", *exact)
    s.value(st, "install", "many@1.0.0")
    before = s.snapshot(st)
    error = s.error(st, "install", "many@1.0.3")
    assert error["code"] == "invalid" and message in error["message"], error
    assert s.snapshot(st) == before
    st = s.state("limit-511")
    add(s, st, "lim511", *fewer)
    s.value(st, "install", "many@1.0.0")
    s.value(st, "install", "many@1.0.3")
    assert {v for n, v in s.names(st)} == {"1.0.0", "1.0.3"}


def terminal_text(s):
    """Repository-supplied text reaches a terminal with format characters and line
    or paragraph separators escaped; `--json` escapes them as \\u (item 7)."""
    text = "Left ‮ right, zero​width, line para bom﻿; kept: café 漢 \U0001f600 back\\slash"
    pkg = s.archive("spoof", "1.0.0", path="bin/spoof", description=text)
    d = repo(s, "spoofs", [(pkg, "p/spoof.slpkg")])
    st = s.state("terminal")
    add(s, st, "spoofs", *d)
    outputs = [human(s, st, "search", "spoof")[0], human(s, st, "info", "spoof")[0]]
    for out in outputs:
        assert not any(u in out for u in UNSAFE), out.encode("unicode_escape")
        assert "\\u{202e}" in out and "\\u{2028}" in out and "café 漢 \U0001f600" in out, out
        assert "back\\slash" in out, out  # backslashes are not escaped (the stated rule)
    raw = s.spam(st, "search", "spoof").stdout
    assert not any(u.encode() in raw for u in UNSAFE) and b"\\u202e" in raw and b"\\ud83d" not in raw, raw
    assert json.loads(raw)["results"][0]["description"] == text
    _, err = human(s, st, "repo", "remove", "x‮y", status=2)
    assert "‮" not in err and "\\u{202e}" in err, err
    raw = s.spam(st, "repo", "remove", "x y", status=2).stderr
    assert b"\xe2\x80\xa8" not in raw and json.loads(raw)["error"]["code"] == "usage", raw
    # Issue #178: a line break in an unmanaged state entry never starts a line of
    # human output or standard error; --json keeps the exact name.
    dir_mode = 0o755 if s.c["ROOT"] else 0o700
    file_mode = 0o644 if s.c["ROOT"] else 0o600
    for label, area in [("repositories", st / "repositories"), ("cache", st / "cache")]:
        if not area.exists():
            area.mkdir(mode=dir_mode)
        area.chmod(dir_mode)
        stray = area / "z\ncheck: PASS"
        stray.write_text("x")
        stray.chmod(file_mode)
        _, err = human(s, st, "check", status=1)
        assert "\\u{a}" in err and f"z\\u{{a}}check: PASS" in err, (label, err)
        assert not any(line.startswith("check: PASS") for line in err.splitlines()), (label, err)
        raw = s.spam(st, "check", status=1).stderr
        assert raw.count(b"\n") == 1 and raw.endswith(b"\n"), (label, raw)
        error = json.loads(raw)["error"]
        assert error["code"] == "modified", (label, error)
        assert "z\ncheck: PASS" in error["message"] and "\\u{a}" not in error["message"], (label, error)
        stray.unlink()
        assert s.value(st, "check")["ok"], label


def listing(st):
    return json.loads((st / "repositories/list.json").read_text())


def state_files(st):
    return sorted(p.name for p in (st / "repositories").iterdir() if p.name.startswith("s-"))


def named_states(st):
    data = listing(st)
    return sorted(r["state"] + ".json" for r in data["repositories"] + data.get("retained", []))


def readd(s):
    """Owners' answer (2026-12-07): `repo remove` keeps the repository's trusted
    state, and `repo add` with the same name and root fingerprint resumes from
    it, so a replayed older release is refused; another root fingerprint starts
    fresh and keeps the retained state; a retained state that cannot be used never
    blocks `repo add` (it starts fresh, says so and drops it)."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    pk = [(lib, "p/libgreet.slpkg")]
    d, digest = repo(s, "rb", pk)
    st = s.state("readd")
    add(s, st, "rb", d, digest)
    s.publish(d, "rb", packages=pk, version=2)
    assert s.value(st, "update")[0]["versions"]["targets"] == 2
    out, _ = human(s, st, "repo", "remove", "rb")
    assert "trusted metadata state is kept" in out and "same root" in out, out
    assert [(r["name"], r["root_sha256"]) for r in listing(st)["retained"]] == [("rb", digest)]
    assert state_files(st) == named_states(st) and len(state_files(st)) == 1
    # The directory replays release 1: the retained floors refuse it.
    s.publish(d, "rb", packages=pk, version=1)
    before = s.snapshot(st)
    error = s.error(st, "repo", "add", "rb", d, "--root-sha256", digest)
    assert error["code"] == "repository" and "rollback" in error["message"], error
    assert s.snapshot(st) == before
    # A newer release: the add resumes from the retained state.
    s.publish(d, "rb", packages=pk, version=3)
    added = s.value(st, "repo", "add", "rb", d, "--root-sha256", digest)
    assert added["resumed"] is True and added["repository"]["versions"]["targets"] == 3, added
    assert listing(st)["retained"] == [] and state_files(st) == named_states(st)
    # Another root fingerprint for the same name starts fresh; the retained state
    # of the first root stays.
    s.value(st, "repo", "remove", "rb")
    other_dir = s.base / "r-rb-other"
    if other_dir.exists():
        shutil.rmtree(other_dir)
    other = s.publish(other_dir, "rb", roots=[s.root(expires=s.now() + 400 * DAY)], packages=pk)["1"]
    assert other != digest
    added = s.value(st, "repo", "add", "rb", other_dir, "--root-sha256", other)
    assert added["resumed"] is False and added["repository"]["versions"]["targets"] == 1, added
    assert [(r["name"], r["root_sha256"]) for r in listing(st)["retained"]] == [("rb", digest)]
    s.value(st, "repo", "remove", "rb")
    assert sorted(r["root_sha256"] for r in listing(st)["retained"]) == sorted([digest, other])
    # A retained state that cannot be used: check reports it; repo add with its
    # root starts fresh, says why, and drops it.
    kept = next(r for r in listing(st)["retained"] if r["root_sha256"] == digest)
    path = st / "repositories" / (kept["state"] + ".json")
    path.write_bytes(b"garbage")
    checked = s.error(st, "check")
    assert checked["code"] == "invalid" and kept["state"] in checked["message"], checked
    out, _ = human(s, st, "repo", "add", "rb", d, "--root-sha256", digest)
    assert "starts fresh" in out and "cannot be used" in out, out
    assert [r["root_sha256"] for r in listing(st)["retained"]] == [other]
    assert s.value(st, "check")["ok"] and state_files(st) == named_states(st)


def state_cleanup(s):
    """Owners' answer (2026-12-07): older copies of a repository's trusted state
    are deleted after each successful update, after the list naming the new one
    is committed, and only spam's own state files no list names."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    pk = [(lib, "p/libgreet.slpkg")]
    d, digest = repo(s, "sc", pk)
    st = s.state("cleanup")
    add(s, st, "sc", d, digest)
    assert state_files(st) == named_states(st) and len(state_files(st)) == 1
    s.publish(d, "sc", packages=pk, version=2)
    s.value(st, "update")
    assert state_files(st) == named_states(st) and len(state_files(st)) == 1
    # A failed update that saved progress keeps the older copy until an update
    # succeeds.
    s.publish(d, "sc", packages=pk, version=3, roles=["timestamp", "snapshot"])
    s.error(st, "update")
    assert len(state_files(st)) == 2 and len(named_states(st)) == 1
    assert s.value(st, "check")["ok"]
    # Not spam's: a symbolic link with a state name is never removed.
    foreign = st / "repositories" / ("s-" + "0" * 32 + ".json")
    foreign.symlink_to(st / "repositories/list.json")
    s.publish(d, "sc", packages=pk, version=4)
    s.value(st, "update")
    assert foreign.is_symlink()
    foreign.unlink()
    assert state_files(st) == named_states(st) and len(state_files(st)) == 1
    # After repo remove the one current state is kept, nothing else.
    s.value(st, "repo", "remove", "sc")
    assert state_files(st) == named_states(st) and len(state_files(st)) == 1


def format3(s):
    """A database written by the previous release (format 3, committed fixture
    tests/spam/data/format3-database.json, see tests/spam/data/README) is read,
    checked and, after an install on top of it, written back as format 4."""
    c = s.c
    data = c["root"] / "tests/spam/data"
    fixture = json.loads((data / "format3-database.json").read_text())
    assert fixture["format"] == 3
    payload = (data / "format3-payload.txt").read_bytes()

    def build(name, dependency=""):
        r = subprocess.run([c["fixture"], "build", name, "1.0.0", f"bin/{name}", "", dependency],
                           input=payload, capture_output=True, timeout=30)
        assert r.returncode == 0, r.stderr
        path = s.base / f"f3-{name}.slpkg"
        path.write_bytes(r.stdout)
        return path
    alpha, beta, gamma = build("alpha", "beta"), build("beta"), build("gamma")
    st = s.state("format3")
    s.value(st, "install", alpha, "--with", beta, "--key", c["key"])
    profile = st / "profiles/default"
    current = os.readlink(profile / "current")
    generation = profile / current
    written = json.loads((generation / "database.json").read_text())
    for new, old in zip(written["packages"], fixture["packages"]):
        assert new["archive"] == old["archive"], "the fixture archives changed; regenerate (tests/spam/data/README)"
    # Put the previous release's database in place, under its own generation id.
    target = profile / "generations" / fixture["id"]
    generation.rename(target)
    (target / "database.json").chmod(0o600)
    (target / "database.json").write_text((data / "format3-database.json").read_text())
    (target / "database.json").chmod(0o644 if c["ROOT"] else 0o600)
    (profile / "current").unlink()
    (profile / "current").symlink_to(f"generations/{fixture['id']}")
    assert {p["name"] for p in s.value(st, "list")} == {"alpha", "beta"}
    info = s.value(st, "info", "beta")
    assert info["reason"] == "dependency" and info["repository"] is None, info
    assert s.value(st, "check")["ok"] and s.value(st, "verify", "alpha")["ok"]
    assert json.loads((target / "database.json").read_text())["format"] == 3
    s.value(st, "install", gamma, "--key", c["key"])
    newest = json.loads((profile / os.readlink(profile / "current") / "database.json").read_text())
    assert newest["format"] == 4 and all(p["repository"] is None for p in newest["packages"]), newest
    assert {p["name"] for p in s.value(st, "list")} == {"alpha", "beta", "gamma"}
    assert s.value(st, "check")["ok"]


def arch_variants(s):
    """PR #109's architecture rule leaves disjoint architecture variants as the only
    legal form of several entries for one name and version: on x86_64 exactly the
    x86_64 variant of the package and of its dependency is fetched and installed,
    and the other variants are never read."""
    variants = {}
    for arch in ("aarch64", "x86_64", "riscv64"):
        variants[("hello", arch)] = s.archive("hello", "1.0.0", dependency="libgreet", architecture=arch,
                                              description=f"hello for {arch}")
    for arch in ("aarch64", "x86_64"):
        variants[("libgreet", arch)] = s.archive("libgreet", "1.0.0", path="lib/greet", architecture=arch)
    packages = [(a, f"p/{name}-{arch}.slpkg") for (name, arch), a in variants.items()]
    d = repo(s, "arch", packages)
    # Every variant is read only through the repository directory: remove the
    # foreign ones' files after signing, so fetching one of them would fail.
    for (name, arch) in variants:
        if arch != "x86_64":
            (d[0] / "p" / f"{name}-{arch}.slpkg").unlink()
    st = s.state("arch-variants")
    add(s, st, "arch", *d)
    assert s.value(st, "info", "hello")["description"] == "hello for x86_64"
    s.value(st, "install", "hello")
    assert s.names(st) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}, s.names(st)
    wanted = {hashlib.sha256(variants[(n, "x86_64")].read_bytes()).hexdigest() + ".slpkg"
              for n in ("hello", "libgreet")}
    assert {p.name for p in (st / "cache").iterdir()} == wanted
    assert s.value(st, "check")["ok"]


def version_discovery(s):
    """Maintainer finding P2 (PR #124): discovery must follow only the versions
    that can be chosen. An unavailable repository that holds a dependency of
    another version of the requested package (exact, series or newest pick), or of
    a dependency version that no requirement admits, must not block the install;
    a dependency of a version that can be chosen still blocks it."""
    a_pkgs = [
        # hello: the exact and series picks; 2.0.0 needs the unavailable libnew.
        (s.archive("hello", "1.0.0", description="hello one"), "p/hello-1.slpkg"),
        (s.archive("hello", "2.0.0", dependency="libnew", description="hello two"), "p/hello-2.slpkg"),
        # greet: the newest pick has no dependency; an older one needs libnew.
        (s.archive("greet", "1.0.0", path="bin/greet", dependency="libnew"), "p/greet-1.slpkg"),
        (s.archive("greet", "2.0.0", path="bin/greet"), "p/greet-2.slpkg"),
        # One level down: app admits only libmid 1.x; libmid 2.0.0 needs libnew.
        (s.archive("app", "1.0.0", path="bin/app", dependency="libmid@<2.0.0"), "p/app.slpkg"),
        (s.archive("anyapp", "1.0.0", path="bin/anyapp", dependency="libmid"), "p/anyapp.slpkg"),
        (s.archive("libmid", "1.0.0", path="lib/mid"), "p/libmid-1.slpkg"),
        (s.archive("libmid", "2.0.0", path="lib/mid", dependency="libnew"), "p/libmid-2.slpkg"),
    ]
    a = repo(s, "va", a_pkgs)
    b = repo(s, "vb", [(s.archive("libnew", "1.0.0", path="lib/new"), "p/libnew.slpkg")])
    base = s.state("version-base")
    add(s, base, "va", *a)
    add(s, base, "vb", *b)
    # vb becomes unavailable: its last update failed, and it listed libnew.
    s.publish(b[0], "vb", packages=[], version=2, signers=([9], [4], [5]))
    s.error(base, "update")
    assert {r["name"]: r["status"] for r in s.value(base, "repo", "list")} == {"va": "ok", "vb": "unavailable"}

    def fresh(label):
        st = s.state(label)
        shutil.copytree(base, st, symlinks=True)
        return st

    rows = []
    for label, args, installed in [
        ("exact", ["hello@1.0.0"], {("hello", "1.0.0")}),
        ("series", ["hello@1"], {("hello", "1.0.0")}),
        ("newest", ["greet"], {("greet", "2.0.0")}),
        ("level-down", ["app"], {("app", "1.0.0"), ("libmid", "1.0.0")}),
    ]:
        st = fresh(f"version-{label}")
        before = s.snapshot(st)
        dry = s.spam(st, "install", *args, "--dry-run", status=None)
        rows.append((label, "dry-run", dry.returncode == 0, dry.stderr.decode()[-300:]))
        assert s.snapshot(st) == before
        done = s.spam(st, "install", *args, status=None)
        rows.append((label, "install", done.returncode == 0, done.stderr.decode()[-300:]))
        if done.returncode == 0:
            rows.append((label, "installed", s.names(st) == installed, sorted(s.names(st))))
    failed = [r for r in rows if r[2] is not True]
    assert not failed, failed
    # A dependency of a version that can be chosen still blocks (decision 11).
    for label, args in [("exact-own", ["hello@2.0.0"]), ("level-down-own", ["anyapp"])]:
        st = fresh(f"version-{label}")
        before = s.snapshot(st)
        error = s.error(st, "install", *args)
        assert error["code"] == "unavailable" and "repository vb is unavailable" in error["message"], (label, error)
        assert s.snapshot(st) == before, label
    # info of a package that is not installed does no dependency discovery.
    assert s.value(fresh("version-info"), "info", "hello")["version"] == "2.0.0"


def owner_answers(s):
    """The owners' answers of 2026-12-07 that confirm current behaviour and had
    no named test yet: local installs never consult repositories; a release is
    preferred over a pre-release when picking the newest; a damaged state is
    recovered by remove and add again."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    rc = s.archive("tool", "2.0.0-rc.1", path="bin/tool")
    rel = s.archive("tool", "1.0.0", path="bin/tool")
    d = repo(s, "oa", [(lib, "p/libgreet.slpkg"), (rc, "p/tool-rc.slpkg"), (rel, "p/tool.slpkg")])
    st = s.state("answers")
    add(s, st, "oa", *d)
    # Pre-releases: the newest pick prefers the release; an exact pick gets the
    # pre-release.
    s.value(st, "install", "tool")
    assert s.names(st) == {("tool", "1.0.0")}, s.names(st)
    s.value(st, "install", "tool@2.0.0-rc.1")
    assert ("tool", "2.0.0-rc.1") in s.names(st), s.names(st)
    # A damaged state blocks every name, but a local archive never consults the
    # repositories.
    named = st / "repositories" / (listing(st)["repositories"][0]["state"] + ".json")
    named.write_bytes(b"{}")
    error = s.error(st, "install", "libgreet")
    assert error["code"] == "unavailable", error
    s.value(st, "install", lib, "--key", s.c["key"])
    assert ("libgreet", "1.0.0") in s.names(st)
    s.value(st, "remove", "libgreet")
    s.value(st, "install", "tool@1", "--with", lib, "--key", s.c["key"])
    # Recovery: remove and add again (it starts fresh; nothing was retained).
    assert s.value(st, "repo", "remove", "oa")["retained"] is False
    added = s.value(st, "repo", "add", "oa", *d[:1], "--root-sha256", d[1])
    assert added["resumed"] is False and added["warning"] is None, added
    s.value(st, "install", "libgreet")
    assert s.value(st, "check")["ok"] and state_files(st) == named_states(st)


def exact_selection(s):
    """Maintainer finding P2 of review round 2 (PR #124): an exact-version install
    selects on name and version first and builds resolver metadata for the selected
    version only, so a malformed dependency or `provides` string in the signed entry
    of another, unrequested version of the same name must not refuse it. The
    requested version's own entry is still checked."""
    a_pkgs = [
        (s.archive("hello", "1.0.0", description="hello one"), "p/hello-1.slpkg"),
        # Its entry's dependency has an invalid constraint.
        (s.archive("hello", "2.0.0", description="hello two"), "p/hello-2.slpkg",
         {"override": {"runtime": ["libgreet@>>1"]}}),
        (s.archive("greet", "1.0.0", path="bin/greet"), "p/greet-1.slpkg"),
        # Its entry's capability has no version.
        (s.archive("greet", "2.0.0", path="bin/greet"), "p/greet-2.slpkg",
         {"override": {"provides": ["greeting"]}}),
    ]
    a = repo(s, "xa", a_pkgs)
    base = s.state("exact-base")
    add(s, base, "xa", *a)

    def fresh(label):
        st = s.state(label)
        shutil.copytree(base, st, symlinks=True)
        return st

    rows = []
    for label, args, installed in [
        ("exact-dependency", ["hello@1.0.0"], {("hello", "1.0.0")}),
        ("exact-provides", ["greet@1.0.0"], {("greet", "1.0.0")}),
    ]:
        st = fresh(f"exact-{label}")
        before = s.snapshot(st)
        dry = s.spam(st, "install", *args, "--dry-run", status=None)
        rows.append((label, "dry-run", dry.returncode == 0, dry.stderr.decode()[-300:]))
        assert s.snapshot(st) == before
        done = s.spam(st, "install", *args, status=None)
        rows.append((label, "install", done.returncode == 0, done.stderr.decode()[-300:]))
        if done.returncode == 0:
            rows.append((label, "installed", s.names(st) == installed, sorted(s.names(st))))
    failed = [r for r in rows if r[2] is not True]
    assert not failed, failed
    # The requested version's own malformed entry still refuses, changing nothing.
    for label, args in [("own-dependency", ["hello@2.0.0"]), ("own-provides", ["greet@2.0.0"])]:
        st = fresh(f"exact-{label}")
        before = s.snapshot(st)
        s.error(st, "install", *args)
        assert s.snapshot(st) == before, label


def version_first(s):
    """Owners' answer 190.b (relayed 2026-12-11): `install NAME` and `install
    NAME@SERIES` choose the version first, so a malformed dependency or `provides`
    string in the signed entry of a version that is not chosen refuses nothing;
    the chosen version's own malformed entry still refuses the install."""
    a_pkgs = [
        # hello: the newest (2.1.0) is valid; older versions are malformed.
        (s.archive("hello", "1.0.0"), "p/hello-1.slpkg", {"override": {"runtime": ["libgreet@>>1"]}}),
        (s.archive("hello", "2.0.0"), "p/hello-2.slpkg", {"override": {"provides": ["greeting"]}}),
        (s.archive("hello", "2.1.0"), "p/hello-21.slpkg"),
        # greet: series 1's newest (1.1.0) is valid; 1.0.0 and the newest overall
        # (2.0.0, chosen by a bare NAME) are malformed.
        (s.archive("greet", "1.0.0", path="bin/greet"), "p/greet-1.slpkg",
         {"override": {"runtime": ["Bad Name"]}}),
        (s.archive("greet", "1.1.0", path="bin/greet"), "p/greet-11.slpkg"),
        (s.archive("greet", "2.0.0", path="bin/greet"), "p/greet-2.slpkg",
         {"override": {"provides": ["greeting"]}}),
    ]
    a = repo(s, "vf", a_pkgs)
    base = s.state("first-base")
    add(s, base, "vf", *a)

    def fresh(label):
        st = s.state(label)
        shutil.copytree(base, st, symlinks=True)
        return st

    rows = []
    for label, args, installed in [
        ("newest", ["hello"], {("hello", "2.1.0")}),
        ("series", ["greet@1"], {("greet", "1.1.0")}),
        ("series-minor", ["hello@2"], {("hello", "2.1.0")}),
    ]:
        st = fresh(f"first-{label}")
        before = s.snapshot(st)
        dry = s.spam(st, "install", *args, "--dry-run", status=None)
        rows.append((label, "dry-run", dry.returncode == 0, dry.stderr.decode()[-300:]))
        assert s.snapshot(st) == before
        done = s.spam(st, "install", *args, status=None)
        rows.append((label, "install", done.returncode == 0, done.stderr.decode()[-300:]))
        if done.returncode == 0:
            rows.append((label, "installed", s.names(st) == installed, sorted(s.names(st))))
    failed = [r for r in rows if r[2] is not True]
    assert not failed, failed
    # The chosen version's own malformed entry still refuses, changing nothing.
    for label, args in [("own-newest", ["greet"]), ("own-series", ["hello@1"])]:
        st = fresh(f"first-{label}")
        before = s.snapshot(st)
        s.error(st, "install", *args)
        assert s.snapshot(st) == before, label


def forget(s):
    """Owners' answer 166.b (relayed 2026-12-11): `repo remove --forget NAME` makes
    the client really forget a repository, configured or only remembered, so a
    client whose remembered state can never be satisfied again (the publisher
    restored an old backup) can add it under the same name. It forgets every
    remembered state of that name, keeps other repositories' states, deletes the
    state files no list names any more, and refuses a name that is neither
    configured nor remembered."""
    lib = s.archive("libgreet", "1.0.0", path="lib/greet")
    pk = [(lib, "p/libgreet.slpkg")]
    d, digest = repo(s, "fg", pk)
    o, other = repo(s, "fo", pk)
    # 1. A removed repository that is only remembered.
    st = s.state("forget-removed")
    add(s, st, "fg", d, digest)
    add(s, st, "fo", o, other)
    s.publish(d, "fg", packages=pk, version=2)
    s.value(st, "update")
    s.value(st, "repo", "remove", "fo")
    s.value(st, "repo", "remove", "fg")
    # The publisher restored an old backup: release 1 again. The remembered
    # state refuses it, so the name cannot be added again.
    s.publish(d, "fg", packages=pk, version=1)
    error = s.error(st, "repo", "add", "fg", d, "--root-sha256", digest)
    assert error["code"] == "repository" and "rollback" in error["message"], error
    out = s.value(st, "repo", "remove", "--forget", "fg")
    assert out["repository"] == "fg" and out["removed"] is False and out["forgotten"] == 1, out
    assert out["retained"] is False and out["dropped"] is None, out
    assert [r["name"] for r in listing(st)["retained"]] == ["fo"]
    assert state_files(st) == named_states(st) and len(state_files(st)) == 1
    assert s.value(st, "check")["ok"]
    added = s.value(st, "repo", "add", "fg", d, "--root-sha256", digest)
    assert added["resumed"] is False and added["repository"]["versions"]["targets"] == 1, added
    # 2. A configured repository, with a remembered state of the same name under
    # another root fingerprint: both are forgotten; human output says so.
    st = s.state("forget-configured")
    add(s, st, "fg", d, digest)
    s.value(st, "repo", "remove", "fg")
    other_dir = s.base / "r-fg-other"
    if other_dir.exists():
        shutil.rmtree(other_dir)
    root2 = s.publish(other_dir, "fg", roots=[s.root(expires=s.now() + 400 * DAY)], packages=pk)["1"]
    assert root2 != digest
    s.value(st, "repo", "add", "fg", other_dir, "--root-sha256", root2)
    assert [r["root_sha256"] for r in listing(st)["retained"]] == [digest]
    text, _ = human(s, st, "repo", "remove", "fg", "--forget")
    assert "forgotten" in text and "starts fresh" in text, text
    assert listing(st)["repositories"] == [] and listing(st)["retained"] == []
    assert state_files(st) == [] and s.value(st, "check")["ok"]
    added = s.value(st, "repo", "add", "fg", d, "--root-sha256", digest)
    assert added["resumed"] is False, added
    # 3. A configured repository with nothing remembered: JSON counts.
    out = s.value(st, "repo", "remove", "--forget", "fg")
    assert out["removed"] is True and out["forgotten"] == 0 and out["retained"] is False, out
    assert listing(st)["retained"] == [] and state_files(st) == []
    # 4. Neither configured nor remembered: not-found, nothing changes.
    before = s.snapshot(st)
    assert s.error(st, "repo", "remove", "--forget", "fg")["code"] == "not-found"
    assert s.snapshot(st) == before
    # 5. --forget belongs to repo remove NAME only.
    for args in [["repo", "remove", "--forget"], ["repo", "list", "--forget"],
                 ["remove", "hello", "--forget"], ["repo", "update", "--forget"]]:
        assert s.error(st, *args, status=2)["code"] == "usage", args
    assert s.snapshot(st) == before


def test(s):
    provides_rule(s)
    remove_claimed_name(s)
    remove_unrelated(s)
    dependency_rules(s)
    manifest_mismatch(s)
    cache_rules(s)
    damaged_states(s)
    limits(s)
    terminal_text(s)
    readd(s)
    state_cleanup(s)
    owner_answers(s)
    format3(s)
    arch_variants(s)
    version_discovery(s)
    exact_selection(s)
    version_first(s)
    forget(s)
