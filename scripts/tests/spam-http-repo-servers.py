"""Stage 8 #10 part 2 (D-118): the server rules of HTTP repositories, through the
real `spam`; loaded by scripts/tests/spam-http-repo-test.py, which passes its
context to `run`.

Covers the review of PR #129 and the owners' answers of 2026-12-07:
- no file without a known SHA-256 is continued on another server (a junk prefix
  and two honest servers with different releases); a continued archive that does
  not match is fetched again from zero on the same server;
- after one archive failed no further download starts (1, 2 and 5 at a time; the
  failing archive first, in the middle, last);
- the 128 MiB bound of one install is checked before any request;
- messages: no stale 404 detail, the `repo add` probe bound, each server's reason;
- the next server is tried when a server's copy fails a check another copy can
  pass (one test per row of D-118's table), and which failures end the update;
- the next root: the main URL's 404 is final; the main URL unreachable and a
  mirror's 404 (today's rule); the freeze bound (503 + 404, control, expiry);
- the pinned root at `repo add` is looked for on every server;
- one overall limit per file over all its servers;
- archives only from the repository's own servers: a full URL makes only that
  package unavailable (171.b); a local repository makes no request;
- `repo set-mirrors`: validation, rollback state kept, error and SIGKILL at each
  checkpoint;
- the "as built" answers, one named test each;
- the per-attempt limits as settings (owners' answer 174.b, D-132): a value in
  the configuration files changes what a slow server is allowed, both ways.
"""
import hashlib
import json
import os
import pty
import shutil
import time


def run(k):
    s, server, httpfixture = k["s"], k["server"], k["httpfixture"]
    invoke, fault, env, snapshot = k["invoke"], k["fault"], k["env"], k["snapshot"]
    matrix, scratch, fault_error, tmp_leftovers = k["matrix"], k["scratch"], k["fault_error"], k["tmp_leftovers"]
    R, root = k["R"], k["root"]
    DAY = R["DAY"]
    ROLES = R["ROLES"]
    servers = []

    def serve(directory):
        srv = httpfixture.RepoServer(directory)
        servers.append(srv)
        return srv

    def fresh_dir(label):
        d = s.base / label
        if d.exists():
            shutil.rmtree(d)
        return d

    def copy(src, label):
        d = fresh_dir(label)
        shutil.copytree(src, d)
        return d

    def tool(version="1.0.0", name="tool"):
        return [(s.archive(name, version, description=f"Tool {version}"), f"p/{name}.slpkg")]

    def row(st):
        return s.value(st, "repo", "list")[0]

    def versions(st):
        return row(st)["versions"]

    def archive_requests(srv, prefix):
        return [(p, h.get("range")) for p, h in srv.requests() if p.startswith(prefix)]

    try:
        splice(locals())
        stop_after_failure(locals())
        size_bound(locals())
        messages(locals())
        next_server(locals())
        root_lookup(locals())
        main_down(locals())
        pinned_root(locals())
        overall_limit(locals())
        own_servers(locals())
        set_mirrors(locals())
        forget_http(locals())
        as_built(locals())
        configured_limits(locals())
    finally:
        for srv in servers:
            srv.stop()


# ------------------------------------------------------------------ item 1
def splice(v):
    """Review item 1: bytes from two servers are never joined into one file that
    nothing can check; a continued archive that does not match is fetched again
    whole from the same server."""
    s, serve, tool, versions = v["s"], v["serve"], v["tool"], v["versions"]
    d = v["fresh_dir"]("splice")
    anchor = s.publish(d, "spl", roots=[s.root()], packages=tool())["1"]
    one = v["copy"](d, "splice-r1")
    primary, bad, good = serve(d), serve(d), serve(d)
    st = s.state("splice")
    s.value(st, "repo", "add", "spl", primary.url, "--root-sha256", anchor, "--mirror", bad.url, "--mirror", good.url)
    s.publish(d, "spl", packages=tool(), version=2)
    # The main URL answers 404 for repository.json (an answer, so it is not down
    # and the mirrors are asked: owners' answer 170.b). A full Content-Length, 100
    # junk bytes, a closed connection: the next server is asked for the whole of
    # repository.json, never `Range: bytes=100-`.
    primary.rule("/repository.json", "status", 404)
    bad.rule("/repository.json", "junkprefix", 100)
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and versions(st)["timestamp"] == 2, rows
    asked = [h.get("range") for p, h in good.requests() if p == "/repository.json"]
    assert asked == [None], good.requests()
    # Two honest servers with different releases of repository.json and one cut
    # connection: release 3 cut after 120 bytes, release 2 whole from the next.
    two = v["copy"](d, "splice-r2")
    s.publish(d, "spl", packages=tool(), version=3)
    st2 = s.state("splice-honest")
    first = serve(one)
    cut, older = serve(d), serve(two)
    s.value(st2, "repo", "add", "spl", first.url, "--root-sha256", anchor, "--mirror", cut.url, "--mirror", older.url)
    assert versions(st2)["timestamp"] == 1
    first.rule("/repository.json", "status", 404)
    cut.rule("/repository.json", "truncate", 120)
    rows = s.value(st2, "update")
    assert rows[0]["last_update"] == "ok" and versions(st2)["timestamp"] == 2, (rows, versions(st2))
    assert [h.get("range") for p, h in older.requests() if p == "/repository.json"] == [None], older.requests()
    # An archive: junk then a cut on the first mirror; the last server continues
    # with Range, the result does not match, and that same server is asked once
    # more, from zero (D-092: a mismatch is the failure of the server that sent
    # it; here it is not).
    # (The main URL stopped: archives at install still come from the mirrors.)
    primary.stop()
    bad.clear()
    good.clear()
    bad.rule("/p/", "junkprefix", 300)
    s.value(st, "install", "tool")
    assert archive_ranges(good) == ["bytes=300-", None], good.requests()
    v["matrix"].append("splice: junk-then-close and two honest releases of repository.json asked whole "
                       "from the next server; a continued archive that does not match fetched again from zero")


def archive_ranges(srv):
    return [h.get("range") for p, h in srv.requests() if p.startswith("/p/")]


# ------------------------------------------------------------------ item 2 and P2
def stop_after_failure(v):
    """Review item 2 and the maintainer's first P2: once one archive has failed on
    every server, no further download starts; running ones finish; nothing is
    installed or cached; the command ends in bounded time."""
    s, serve = v["s"], v["serve"]
    d = v["fresh_dir"]("stop")
    libs = [(s.archive(f"lib{i}", "1.0.0", path=f"lib/l{i}", description=f"Library {i}"), f"p/lib{i}.slpkg")
            for i in range(9)]
    meta = s.archive("meta", "1.0.0", dependency=";".join(f"lib{i}" for i in range(9)), description="All")
    anchor = s.publish(d, "stop", roots=[s.root()], packages=[*libs, (meta, "p/meta.slpkg")])["1"]
    srv = serve(d)
    st = s.state("stop")
    s.value(st, "repo", "add", "stop", srv.url, "--root-sha256", anchor)
    # The queue order is the order of the requests with one download at a time.
    one = dict(v["env"], SPAM_TEST_CONCURRENCY="1")
    srv.clear()
    s.spam(st, "install", "meta", "--dry-run", executable=v["fault"], environment=one)
    order = [p for p in srv.paths() if p.startswith("/p/")]
    assert len(order) == 10, order
    delay = 0.3
    rows = []
    for parallel in (1, 2, 5):
        environment = dict(v["env"], SPAM_TEST_CONCURRENCY=str(parallel))
        for position in (0, 4, 9):
            failing = order[position]
            srv.clear()
            srv.rule(failing, "status", 500)
            srv.rule("/p/", "delay", delay)
            before = v["snapshot"](st)
            started = time.monotonic()
            error = v["fault_error"](s.spam(st, "install", "meta", executable=v["fault"], environment=environment, status=1))
            took = time.monotonic() - started
            asked = [p for p in srv.paths() if p.startswith("/p/")]
            # Started: every archive before the failing one, the failing one, and
            # at most `parallel - 1` after it (started together with it).
            assert error["code"] == "fetch" and failing.split("/")[-1].split(".")[0] in error["message"], (parallel, position, error)
            assert set(order[:position + 1]) <= set(asked), (parallel, position, asked)
            assert position + 1 <= len(asked) <= min(10, position + parallel), (parallel, position, asked)
            assert not set(asked) & set(order[position + parallel:]), (parallel, position, asked)
            assert v["snapshot"](st) == before and not (st / "cache").exists(), (parallel, position)
            # Waves of `parallel` downloads of `delay` seconds up to the failing one,
            # one more wave for those running, plus the command itself.
            bound = (position // parallel + 2) * delay + 6
            assert took < bound, (parallel, position, took, bound)
            rows.append(f"{parallel}/{position}:{len(asked)}")
    v["matrix"].append("no download after a failed archive (parallel/position:requests): " + " ".join(rows))


# ------------------------------------------------------------------ item 3
def size_bound(v):
    """Review item 3: signed lengths of one install over 128 MiB are refused
    before any archive is requested."""
    s, serve = v["s"], v["serve"]
    d = v["fresh_dir"]("big")
    big = 70 << 20
    a = s.archive("biga", "1.0.0", path="bin/biga", description="Big A")
    b = s.archive("bigb", "1.0.0", path="bin/bigb", dependency="biga", description="Big B")
    anchor = s.publish(d, "big", roots=[s.root()], packages=[
        (a, "p/biga.slpkg", {"override": {"length": big}}),
        (b, "p/bigb.slpkg", {"override": {"length": big}})])["1"]
    srv = serve(d)
    st = s.state("big")
    s.value(st, "repo", "add", "big", srv.url, "--root-sha256", anchor)
    srv.clear()
    error = s.error(st, "install", "bigb")
    assert "exceed 128 MiB" in error["message"], error
    assert srv.paths() == [], srv.paths()
    listing = s.base / "oversized-import"
    listing.write_bytes(b"# spam export 1\nbigb@1.0.0\n")
    error = s.error(st, "import", str(listing))
    assert error["code"] == "invalid" and "import" in error["message"], error
    assert "128 MiB" in error["message"] and "smaller" in error["message"], error
    assert not srv.paths() and not s.names(st), srv.paths()
    # One of them alone is within the bound: it is requested (and then refused,
    # since its real length differs from the signed one).
    srv.clear()
    error = s.error(st, "install", "biga")
    assert error["code"] in ("untrusted", "fetch") and [p for p in srv.paths() if p.startswith("/p/")], (error, srv.paths())
    old = s.archive("bigb", "0.9.0")
    s.publish(d, "big", packages=[(old, "p/old.slpkg")], version=2)
    s.value(st, "update")
    s.value(st, "install", "bigb")
    s.publish(d, "big", packages=[
        (old, "p/old.slpkg"),
        (a, "p/biga.slpkg", {"override": {"length": big}}),
        (b, "p/bigb.slpkg", {"override": {"length": big}})], version=3)
    s.value(st, "update")
    srv.clear()
    error = s.error(st, "upgrade")
    assert "128 MiB" in error["message"] and "spam upgrade NAME" not in error["message"], error
    assert error["code"] == "invalid" and "an upgrade is refused" in error["message"], error
    assert srv.paths() == [], srv.paths()
    v["matrix"].append("128 MiB per install: 2 x 70 MiB signed, refused before any request")


# ------------------------------------------------------------------ item 4
def messages(v):
    """Review item 4: no stale 404 detail on an unrelated error; the `repo add`
    probe names its bound; an archive failure names each server's reason."""
    s, serve, tool = v["s"], v["serve"], v["tool"]
    # An expired root after the walk's 404 for the next root version.
    sample = "repository update failed: exp (127.0.0.1:40469: root metadata has expired)"
    assert not v["httpfixture"].answered_status(sample, 404)
    assert v["httpfixture"].answered_status(sample + " HTTP 404", 404)
    assert v["httpfixture"].answered_status(sample + " server answered HTTP status 404", 404)
    expired_path = "repository update failed: exp (http://127.0.0.1:8080/404/repo: root metadata has expired)"
    assert not v["httpfixture"].answered_status(expired_path, 404)
    d = v["fresh_dir"]("expiring")
    expires = s.now() + 8
    anchor = s.publish(d, "exp", roots=[s.root(expires=expires)], packages=tool())["1"]
    srv = serve(d)
    st = s.state("expiring")
    s.value(st, "repo", "add", "exp", srv.url, "--root-sha256", anchor)
    while s.now() <= expires + 1:
        time.sleep(0.5)
    error = s.error(st, "update")
    assert "expired" in error["message"] and not v["httpfixture"].answered_status(error["message"], 404), error
    assert s.value(st, "repo", "list")[0]["last_update"] == "expired:root", s.value(st, "repo", "list")
    # A server that answers every root version with a valid-looking file that is
    # not the pinned one: 1,024 versions at most, then the error says so.
    junk = serve(d)
    junk.rule("/metadata/root/", "junk", 300)
    st2 = s.state("probe")
    error = s.error(st2, "repo", "add", "x", junk.url, "--root-sha256", "ab" * 32)
    asked = [p for p in junk.paths() if p.startswith("/metadata/root/")]
    assert "none of root metadata versions 1 to 1024 has the given SHA-256" in error["message"], error
    assert len(asked) == 1024 and asked[-1] == "/metadata/root/1024.json", (len(asked), asked[-1:])
    assert not st2.exists()
    # Each server and its own reason, never "on every server".
    d2 = v["fresh_dir"]("reasons")
    anchor2 = s.publish(d2, "why", roots=[s.root()], packages=tool())["1"]
    p0, p1, p2 = serve(d2), serve(d2), serve(d2)
    st3 = s.state("reasons")
    s.value(st3, "repo", "add", "why", p0.url, "--root-sha256", anchor2, "--mirror", p1.url, "--mirror", p2.url)
    p0.stop()
    p1.rule("/p/", "truncate", 50)
    p2.rule("/p/", "tamper")
    error = s.error(st3, "install", "tool")
    message = error["message"]
    assert error["code"] == "untrusted" and "on every server" not in message, error
    assert f"127.0.0.1:{p0.port}: connection failed" in message and f"127.0.0.1:{p1.port}: " in message \
        and f"127.0.0.1:{p2.port}: " in message, message
    v["matrix"].append("messages: no stale 404 detail, the 1,024-version probe bound, each server's own reason")


# ------------------------------------------------------------------ owners: next server
def next_server(v):
    """Owners' answer 2026-12-07: a copy that fails a check another server's copy
    could pass moves on to the next server; D-118's table, one test per row."""
    s, serve, tool, versions, row = v["s"], v["serve"], v["tool"], v["versions"], v["row"]
    d = v["fresh_dir"]("next")
    anchor = s.publish(d, "nx", roots=[s.root()], packages=tool())["1"]
    r1 = v["copy"](d, "next-r1")
    s.publish(d, "nx", packages=tool(), version=2)
    r2 = v["copy"](d, "next-r2")
    s.publish(d, "nx", packages=tool(), version=3)
    # Copies of release 3 that fail one check each.
    expired = v["copy"](r2, "next-expired")
    s.publish(expired, "nx", packages=tool(), version=3, issued=s.now() - 3 * DAY_(v),
              expires=[s.now() - 10, s.now() + 7 * DAY_(v), s.now() + 30 * DAY_(v)])
    wrongkey = v["copy"](r2, "next-wrongkey")
    s.publish(wrongkey, "nx", packages=tool(), version=3, signers=([4], [4], [5]))

    def client(label, *dirs):
        """A client trusting release 2; servers: a main URL whose repository.json
        is junk (an answer, so it is not down: owners' answer 170.b; its copy
        fails, so a new pass starts at the first mirror), then `dirs`."""
        main = serve(r2)
        mirrors = [serve(x) for x in dirs]
        st = s.state(label)
        args = []
        for m in mirrors:
            args += ["--mirror", m.url]
        s.value(st, "repo", "add", "nx", main.url, "--root-sha256", anchor, *args)
        assert versions(st)["timestamp"] == 2
        main.rule("/repository.json", "junk", 200)
        return st, main, mirrors

    moved = []
    # Rows that move on: each first mirror fails one check; the second is fresh.
    for label, bad, rule, code in [
        ("rollback", r1, None, "rollback:timestamp"),
        ("expired", expired, None, "expired:timestamp"),
        ("signature", wrongkey, None, "signature:timestamp"),
        ("malformed", d, ("/repository.json", "junk", 200), "malformed:timestamp"),
    ]:
        st, main, (m1, m2) = client(f"next-{label}", bad, d)
        if rule:
            m1.rule(*rule)
        rows = s.value(st, "update")
        assert rows[0]["last_update"] == "ok" and versions(st)["timestamp"] == 3, (label, rows)
        assert "/repository.json" in m2.paths(), (label, m2.paths())
        # The new pass starts after the server whose copy failed: it is asked once.
        assert m1.paths().count("/repository.json") == 1, (label, m1.paths())
        # Every server with that failure: the update ends, naming each server.
        st2, main2, (n1, n2) = client(f"next-{label}-all", bad, bad)
        if rule:
            n1.rule(*rule)
            n2.rule(*rule)
        error = s.error(st2, "update")
        assert row(st2)["last_update"] == code and versions(st2)["timestamp"] == 2, (label, row(st2), error)
        assert f"127.0.0.1:{n1.port}: " in error["message"] and f"127.0.0.1:{n2.port}: " in error["message"], error
        assert n1.paths().count("/repository.json") == 1 and n2.paths().count("/repository.json") == 1, \
            (label, n1.paths(), n2.paths())
        moved.append(label)
    # Rows that end the update at once: the download library already asked every
    # server for that file (a transport failure, a missing file, a wrong length or
    # SHA-256 of a pinned file).
    for label, rule, code in [
        ("transport", ("/repository.json", "status", 503), "transport:timestamp:net-status-503"),
        ("missing", ("/repository.json", "status", 404), "missing:timestamp"),
        ("binding", ("/metadata/snapshot/", "tamper"), "binding:snapshot"),
    ]:
        st, main, (m1, m2) = client(f"end-{label}", d, d)
        m1.rule(*rule)
        m2.rule(*rule)
        error = s.error(st, "update")
        assert row(st)["last_update"] == code and versions(st)["timestamp"] in (2, 3), (label, row(st), error)
        assert versions(st)["targets"] == 2, (label, versions(st))
        moved.append(f"{label} ends")
    # A key rotation, and a stale mirror whose timestamp the old key signed: after
    # the rotation it fails as `signature:timestamp` (the recovery reset leaves no
    # usable timestamp), and the next server's copy is used.
    rd = v["fresh_dir"]("rotate")
    ra = s.publish(rd, "rot", roots=[s.root()], packages=tool())["1"]
    stale = v["copy"](rd, "rotate-stale")
    roles = json.loads(json.dumps(ROLES_(v)))
    roles["timestamp"] = {"keys": [6], "threshold": 1}
    s.publish(rd, "rot", roots=[s.root(version=2, roles=roles)], packages=tool(), version=2, signers=([6], [4], [5]))
    main, m1, m2 = serve(stale), serve(stale), serve(rd)
    st = s.state("rotate")
    s.value(st, "repo", "add", "rot", main.url, "--root-sha256", ra, "--mirror", m1.url, "--mirror", m2.url)
    # The main URL serves the rotated root but a junk repository.json (it is not
    # down: owners' answer 170.b): the next pass starts at the stale mirror.
    main.root = os.path.realpath(rd)
    main.rule("/repository.json", "junk", 200)
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and versions(st)["root"] == 2 and versions(st)["timestamp"] == 2, (rows, versions(st))
    v["matrix"].append("next server: " + ", ".join(moved) + "; rotation with a stale mirror (signature) moves on")


def DAY_(v):
    return v["R"]["DAY"]


def ROLES_(v):
    return v["R"]["ROLES"]


# ------------------------------------------------------------------ owners: next root
def root_lookup(v):
    """Owners' answer 2026-12-07: a 404 for the next root from the main URL is
    final; mirrors are asked only when the main URL fails another way. Owners'
    answer 170.b (2026-12-11): that other way must be an answer (here a root file
    over its bound); the main URL down fails the update, so a stale mirror's 404
    cannot freeze the client (review item 8's freeze case)."""
    s, serve, tool, versions, row = v["s"], v["serve"], v["tool"], v["versions"], v["row"]
    d = v["fresh_dir"]("rootlook")
    now = s.now()
    anchor = s.publish(d, "rl", roots=[s.root()], packages=tool(), version=1,
                       expires=[now + 40, now + 7 * DAY_(v), now + 30 * DAY_(v)])["1"]
    stale = v["copy"](d, "rootlook-stale")
    roles = json.loads(json.dumps(ROLES_(v)))
    roles["timestamp"] = {"keys": [6], "threshold": 1}
    s.publish(d, "rl", roots=[s.root(version=2, roles=roles)], packages=tool(), version=2, signers=([6], [4], [5]))
    # The main URL answers 404 for root 2: final, the mirror (which has it) is not
    # asked, and the update reads release 1 from the main URL.
    main, mirror = serve(stale), serve(d)
    st = s.state("rootlook")
    s.value(st, "repo", "add", "rl", main.url, "--root-sha256", anchor, "--mirror", mirror.url)
    assert mirror.paths() == [], mirror.paths()
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and versions(st)["root"] == 1 and mirror.paths() == [], (rows, mirror.paths())
    # The main URL failing another way that is an answer (a root file over its
    # bound): the mirror is asked and has root 2.
    main.rule("/metadata/root/", "endless")
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and versions(st)["root"] == 2, (rows, versions(st))
    # Freeze (review item 8, owners' answer 170.b): the main URL (which now serves
    # root 2) down with 503, a stale mirror that would answer 404: the update
    # fails and the stale mirror is not asked; nothing changes.
    honest, stale_mirror = serve(stale), serve(stale)
    st2 = s.state("freeze")
    s.value(st2, "repo", "add", "rl", honest.url, "--root-sha256", anchor, "--mirror", stale_mirror.url)
    honest.root = os.path.realpath(d)
    honest.rule("/", "status", 503)
    stale_mirror.clear()
    error = s.error(st2, "update")
    assert row(st2)["last_update"] == "transport:root:net-status-503" and versions(st2)["root"] == 1, (row(st2), error)
    assert stale_mirror.paths() == [], stale_mirror.paths()
    assert f"127.0.0.1:{honest.port}: " in error["message"] and f"127.0.0.1:{stale_mirror.port}" not in error["message"], error
    # The main URL answers again: its root 2 is read.
    honest.clear()
    rows = s.value(st2, "update")
    assert rows[0]["last_update"] == "ok" and versions(st2)["root"] == 2, (rows, versions(st2))
    v["matrix"].append("next root: main URL's 404 final, a root over its bound asks the mirror; "
                       "main URL down (503) with a stale mirror fails the update, the mirror not asked")


# ------------------------------------------------------------------ owners: main address down
def main_down(v):
    """Owners' answer 170.b (2026-12-11): the update fails whenever the main
    address is down, so mirrors help only while it works. The agent's strictest
    reading (D-118, awaiting the owners): down is any failure of the main address
    that is no answer about the file (no connection, a timeout, an HTTP error
    other than 404/410, a broken or redirected answer); a 404/410 or a copy that is
    wrong or too large is an answer. It covers every metadata file of `repo add`
    (the pinned root included) and `update` in a pass that asks the main address;
    archives at install still come from the mirrors."""
    s, serve, tool, versions, row = v["s"], v["serve"], v["tool"], v["versions"], v["row"]
    d = v["fresh_dir"]("down")
    anchor = s.publish(d, "dn", roots=[s.root()], packages=tool())["1"]
    one = v["copy"](d, "down-r1")
    s.publish(d, "dn", packages=tool(), version=2)

    def client(label):
        """A client trusting release 1 of a main URL, with one mirror of release 2."""
        main, mirror = serve(one), serve(d)
        st = s.state(label)
        s.value(st, "repo", "add", "dn", main.url, "--root-sha256", anchor, "--mirror", mirror.url)
        assert versions(st)["timestamp"] == 1
        main.root, mirror.root = os.path.realpath(d), os.path.realpath(d)
        mirror.clear()
        return st, main, mirror

    cases = []
    # Question 170: the main URL unreachable, a mirror that would answer "no newer
    # root". The update fails at the first file; the mirror is not asked.
    st, main, mirror = client("down-stopped")
    main.stop()
    # Archives at install still come from the mirror (before the update below
    # fails and makes the repository unavailable).
    s.value(st, "install", "tool")
    assert mirror.paths() == ["/p/tool.slpkg"], mirror.paths()
    mirror.clear()
    error = s.error(st, "update")
    assert error["code"] == "repository" and row(st)["last_update"] == "transport:root:net-connect", (row(st), error)
    assert mirror.paths() == [] and versions(st)["timestamp"] == 1, (mirror.paths(), versions(st))
    assert f"127.0.0.1:{main.port}: connection failed" in error["message"] \
        and f"127.0.0.1:{mirror.port}" not in error["message"] and "main address" in error["message"], error
    cases.append("unreachable")
    # Down for one file only: 503 for repository.json, then for a listed file.
    for label, prefix, code in [("timestamp", "/repository.json", "transport:timestamp:net-status-503"),
                                ("targets", "/metadata/targets/", "transport:targets:net-status-503")]:
        st, main, mirror = client(f"down-{label}")
        main.rule(prefix, "status", 503)
        error = s.error(st, "update")
        assert row(st)["last_update"] == code and versions(st)["targets"] == 1, (label, row(st), error)
        assert not [p for p in mirror.paths() if p.startswith(prefix)], (label, mirror.paths())
        cases.append(f"503 for {label}")
    # A silent main URL: a timeout is down too.
    st, main, mirror = client("down-silent")
    main.rule("/repository.json", "silent", 8)
    limited = dict(v["env"], SPAM_TEST_HTTP_LIMITS="1000,1000,3000")
    error = v["fault_error"](s.spam(st, "update", executable=v["fault"], environment=limited, status=1))
    assert row(st)["last_update"] == "transport:timestamp:net-timeout", (row(st), error)
    assert "/repository.json" not in mirror.paths(), mirror.paths()
    cases.append("silent")
    # Answers are not down: a 404 and a wrong copy of a listed file; the mirror's
    # copies are used.
    st, main, mirror = client("down-answers")
    main.rule("/repository.json", "status", 404)
    main.rule("/metadata/targets/", "tamper")
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and versions(st)["targets"] == 2, (rows, versions(st))
    assert "/repository.json" in mirror.paths() and "/metadata/targets/2.json" in mirror.paths(), mirror.paths()
    cases.append("404 and a wrong copy ask the mirror")
    # `repo add` with the main URL down: nothing is added, the mirror (which has
    # the pinned root) is not asked.
    gone, mirror = serve(d), serve(d)
    gone.stop()
    st = s.state("down-add")
    error = s.error(st, "repo", "add", "dn", gone.url, "--root-sha256", anchor, "--mirror", mirror.url)
    assert error["code"] == "repository" and f"127.0.0.1:{gone.port}: connection failed" in error["message"], error
    assert mirror.paths() == [] and not st.exists(), (mirror.paths(), error)
    cases.append("repo add with the main URL down")
    v["matrix"].append("main address down fails the update (170.b): " + ", ".join(cases))


# ------------------------------------------------------------------ maintainer P2: pinned root
def pinned_root(v):
    """The maintainer's second P2: at `repo add` the pinned root is looked for on
    every server; a copy that is not the pinned one, or an oversized body, moves
    on to the next server for the same version."""
    s, serve, tool = v["s"], v["serve"], v["tool"]
    d = v["fresh_dir"]("pin")
    anchor = s.publish(d, "pin", roots=[s.root()], packages=tool())["1"]
    other = v["fresh_dir"]("pin-other")
    other_anchor = s.publish(other, "pin", roots=[s.root(expires=s.now() + 400 * DAY_(v))], packages=tool())["1"]
    assert other_anchor != anchor
    wrong, right = serve(other), serve(d)
    st = s.state("pin")
    added = s.value(st, "repo", "add", "pin", wrong.url, "--root-sha256", anchor, "--mirror", right.url)
    assert added["repository"]["root_sha256"] == anchor and "/metadata/root/1.json" in right.paths(), (added, right.paths())
    # An endless body for root 1 on the main URL: cut at the root bound, then the
    # mirror's copy.
    endless, good = serve(d), serve(d)
    endless.rule("/metadata/root/1.json", "endless")
    st2 = s.state("pin-endless")
    started = time.monotonic()
    s.value(st2, "repo", "add", "pin", endless.url, "--root-sha256", anchor, "--mirror", good.url)
    assert time.monotonic() - started < 15, time.monotonic() - started
    # No server has the pinned copy: the error says so; nothing added.
    a, b = serve(other), serve(other)
    st3 = s.state("pin-none")
    error = s.error(st3, "repo", "add", "pin", a.url, "--root-sha256", anchor, "--mirror", b.url)
    assert error["code"] == "repository" and "SHA-256" in error["message"], error
    assert "/metadata/root/1.json" in a.paths() and "/metadata/root/1.json" in b.paths(), (a.paths(), b.paths())
    assert not st3.exists()
    v["matrix"].append("pinned root at repo add: another copy, an endless body, none on any server")


# ------------------------------------------------------------------ owners: overall limit
def overall_limit(v):
    """Owners' answer 2026-12-07: one limit per file over all its servers. Each
    server stays inside every per-attempt limit (a byte every 0.5 s, cut after
    5 s; limits 1 s connect, 1.5 s idle, 6 s total) and redirects to another;
    the file still ends at total + (servers - 1) x (connect + idle) = 6 + 2 x 2.5
    = 11 s, not after 3 x 6 s."""
    s, serve, tool = v["s"], v["serve"], v["tool"]
    d = v["fresh_dir"]("limit")
    anchor = s.publish(d, "lim", roots=[s.root()], packages=tool())["1"]
    m0, m1, m2 = serve(d), serve(d), serve(d)
    st = s.state("limit")
    s.value(st, "repo", "add", "lim", m0.url, "--root-sha256", anchor, "--mirror", m1.url, "--mirror", m2.url)
    for m in (m0, m1, m2):
        m.rule("/p/tool.slpkg", "redirect", "/p/slow/tool.slpkg")
        m.rule("/p/slow/", "dripcut", (0.5, 5.0, "p/tool.slpkg"))
    limited = dict(v["env"], SPAM_TEST_HTTP_LIMITS="1000,1500,6000")
    started = time.monotonic()
    error = v["fault_error"](s.spam(st, "install", "tool", executable=v["fault"], environment=limited, status=1))
    took = time.monotonic() - started
    assert error["code"] == "fetch" and "overall limit" in error["message"], error
    assert 10 < took < 16, took
    v["matrix"].append(f"overall limit per file: 3 servers inside every per-attempt limit, with redirects, ended after {took:.1f} s")
    root_limits(v)


def root_limits(v):
    """The per-file limit also covers the files fetched one server at a time or
    again in a later pass (review of PR #130's remark): limits 1 s connect, 1 s
    idle, 6 s total, so one file over 3 servers gets 6 + 2 x (1 + 1) = 10 s in all.
    Each server stays inside every per-attempt limit: a root file dripped and cut
    after 5.5 s, a stale timestamp delivered whole in 4.5 s. The main URL answers
    the root files at once with a root over its bound and is therefore not down
    (owners' answer 170.b), so the mirrors are asked."""
    s, serve, tool, row = v["s"], v["serve"], v["tool"], v["row"]
    limited = dict(v["env"], SPAM_TEST_HTTP_LIMITS="1000,1000,6000")
    took = {}
    # The pinned root at `repo add`, asked of each server in turn.
    d = v["fresh_dir"]("limit-pin")
    anchor = s.publish(d, "lp", roots=[s.root()], packages=tool())["1"]
    m0, m1, m2 = serve(d), serve(d), serve(d)
    m0.rule("/metadata/root/1.json", "endless")
    for m in (m1, m2):
        m.rule("/metadata/root/1.json", "dripcut", (0.5, 5.5))
    st = s.state("limit-pin")
    started = time.monotonic()
    error = v["fault_error"](s.spam(st, "repo", "add", "lp", m0.url, "--root-sha256", anchor, "--mirror", m1.url,
                                    "--mirror", m2.url, executable=v["fault"], environment=limited, status=1))
    took["pinned root"] = time.monotonic() - started
    assert "overall limit" in error["message"] and not st.exists(), error
    assert 9 < took["pinned root"] < 12.5, took
    # The next root: the main URL answers with a root over its bound (not a 404),
    # then each mirror fails slowly.
    for m in (m0, m1, m2):
        m.clear()
    st = s.state("limit-next-root")
    s.value(st, "repo", "add", "lp", m0.url, "--root-sha256", anchor, "--mirror", m1.url, "--mirror", m2.url)
    s.publish(d, "lp", roots=[s.root(version=2)], packages=tool(), version=2)
    m0.rule("/metadata/root/2.json", "endless")
    for m in (m1, m2):
        m.rule("/metadata/root/2.json", "dripcut", (0.5, 5.5))
    started = time.monotonic()
    error = v["fault_error"](s.spam(st, "update", executable=v["fault"], environment=limited, status=1))
    took["next root"] = time.monotonic() - started
    assert row(st)["last_update"] == "transport:root:net-timeout" and "overall limit" in error["message"], (row(st), error)
    assert 9 < took["next root"] < 12.5, took
    # The timestamp, fetched again in each pass: every server delivers a stale
    # (older) copy in 4.5 s; the third pass has 1 s left of the file's 10 s.
    t = v["fresh_dir"]("limit-passes")
    ta = s.publish(t, "lt", roots=[s.root()], packages=tool())["1"]
    old = v["copy"](t, "limit-passes-r1")
    s.publish(t, "lt", packages=tool(), version=2)
    fresh, a, b, c = serve(t), serve(old), serve(old), serve(old)
    st = s.state("limit-passes")
    s.value(st, "repo", "add", "lt", fresh.url, "--root-sha256", ta)
    s.value(st, "repo", "set-mirrors", "lt", "--mirror", b.url, "--mirror", c.url)
    # The main URL now serves the stale copy too (the fresh server is gone).
    fresh.root = a.root
    for m in (fresh, b, c):
        m.rule("/repository.json", "dripall", 4.5)
    started = time.monotonic()
    error = v["fault_error"](s.spam(st, "update", executable=v["fault"], environment=limited, status=1))
    took["timestamp over passes"] = time.monotonic() - started
    assert row(st)["last_update"] == "transport:timestamp:net-timeout" and row(st)["versions"]["timestamp"] == 2, (row(st), error)
    assert 9 < took["timestamp over passes"] < 12.5, took
    v["matrix"].append("per-file limit over servers and passes: " + ", ".join(f"{k} {t:.1f} s" for k, t in took.items()))


# ------------------------------------------------------------------ owners: archives from own servers
def own_servers(v):
    """Owners' answer 171.b (2026-12-11): an archive named by a full URL in an HTTP
    repository's metadata makes only that package unavailable; the update, `repo
    add`, search and info go on as for a local directory, and installing it is
    refused (`unsupported`) before any request. A local directory never causes a
    network request (review item 7, M)."""
    s, serve, tool, row = v["s"], v["serve"], v["tool"], v["row"]
    listener = serve(s.base)
    d = v["fresh_dir"]("fullurl")
    entry = (s.archive("remote", "1.0.0", description="Remote"), f"{listener.url}/x/remote.slpkg")
    anchor = s.publish(d, "full", roots=[s.root()], packages=[*tool(), entry])["1"]
    srv = serve(d)
    st = s.state("fullurl")
    s.value(st, "repo", "add", "full", srv.url, "--root-sha256", anchor)
    assert row(st)["last_update"] == "ok", row(st)
    assert [r["name"] for r in s.value(st, "search", "remote")["results"]] == ["remote"]
    assert s.value(st, "info", "remote")["version"] == "1.0.0"
    listener.clear()
    error = s.error(st, "install", "remote")
    assert error["code"] == "unsupported" and "full URL" in error["message"], error
    assert listener.paths() == [], listener.paths()
    # An existing repository whose new release names one: the update succeeds.
    d2 = v["fresh_dir"]("fullurl2")
    anchor2 = s.publish(d2, "full", roots=[s.root()], packages=tool())["1"]
    srv2 = serve(d2)
    st2 = s.state("fullurl2")
    s.value(st2, "repo", "add", "full", srv2.url, "--root-sha256", anchor2)
    s.publish(d2, "full", packages=[*tool(), entry], version=2)
    s.value(st2, "update")
    assert row(st2)["last_update"] == "ok" and v["versions"](st2)["targets"] == 2, row(st2)
    error = s.error(st2, "install", "remote")
    assert error["code"] == "unsupported" and "full URL" in error["message"], error
    assert listener.paths() == [], listener.paths()
    # A local directory naming a full URL: refused, no request anywhere.
    d3 = v["fresh_dir"]("fullurl-local")
    anchor3 = s.publish(d3, "loc", roots=[s.root()], packages=[entry])["1"]
    st3 = s.state("fullurl-local")
    s.value(st3, "repo", "add", "loc", str(d3), "--root-sha256", anchor3)
    listener.clear()
    error = s.error(st3, "install", "remote")
    assert error["code"] == "unsupported" and "full URL" in error["message"], error
    assert listener.paths() == [], listener.paths()
    v["matrix"].append("full archive URLs: only that package unavailable (unsupported, no request), HTTP and local")


# ------------------------------------------------------------------ owners: set-mirrors
def set_mirrors(v):
    """Owners' answer 2026-12-07: `spam repo set-mirrors NAME [--mirror URL ...]`
    replaces the mirrors and keeps everything else, rollback protection included."""
    s, serve, tool, versions, row = v["s"], v["serve"], v["tool"], v["versions"], v["row"]
    d = v["fresh_dir"]("setm")
    anchor = s.publish(d, "sm", roots=[s.root()], packages=tool())["1"]
    old = v["copy"](d, "setm-r1")
    s.publish(d, "sm", packages=tool(), version=2)
    s.publish(d, "sm", packages=tool(), version=3)
    main, m1, stale = serve(d), serve(d), serve(old)
    st = s.state("setm")
    s.value(st, "repo", "add", "sm", main.url, "--root-sha256", anchor, "--mirror", m1.url)
    assert versions(st)["timestamp"] == 3
    def states():
        return [(p.name, hashlib.sha256(p.read_bytes()).hexdigest())
                for p in sorted((st / "repositories").iterdir()) if p.name != "list.json"]
    before = states()
    # Validation as for repo add.
    for bad, text in [("https://127.0.0.1/m", "https://"), (main.url, "equals the repository URL"),
                      ("/srv/x", "http:// URL")]:
        error = s.error(st, "repo", "set-mirrors", "sm", "--mirror", bad, status=None)
        assert text in error["message"], (bad, error)
    error = s.error(st, "repo", "set-mirrors", "sm", "--mirror", m1.url, "--mirror", m1.url + "/", status=2)
    assert "twice" in error["message"], error
    nine = [f"http://127.0.0.1:{9000 + i}/" for i in range(9)]
    error = s.error(st, "repo", "set-mirrors", "sm", *sum((["--mirror", m] for m in nine), []), status=2)
    assert "at most 8" in error["message"], error
    assert s.error(st, "repo", "set-mirrors", "nosuch", "--mirror", m1.url)["code"] == "not-found"
    # The stale server as the only mirror: the trusted state and floors stay.
    changed = s.value(st, "repo", "set-mirrors", "sm", "--mirror", stale.url)
    assert changed["repository"]["mirrors"] == [stale.url + "/"] and changed["repository"]["url"] == main.url + "/", changed
    assert states() == before, (before, states())
    # The main URL answers with a junk repository.json (not down: owners' answer
    # 170.b), so the stale mirror is asked in a new pass.
    main.rule("/repository.json", "junk", 200)
    error = s.error(st, "update")
    assert row(st)["last_update"] == "rollback:timestamp" and versions(st)["timestamp"] == 3, (row(st), error)
    # No mirrors at all.
    cleared = s.value(st, "repo", "set-mirrors", "sm")
    assert cleared["repository"]["mirrors"] == [], cleared
    # A local repository has no mirrors to set.
    ld = v["fresh_dir"]("setm-local")
    la = s.publish(ld, "lc", roots=[s.root()], packages=tool())["1"]
    s.value(st, "repo", "add", "lc", str(ld), "--root-sha256", la)
    error = s.error(st, "repo", "set-mirrors", "lc", "--mirror", m1.url)
    assert "mirrors need an http:// or https:// repository URL" in error["message"], error
    # #124's retained states pass through untouched; the list is written in its
    # current format (3: it has an HTTP repository).
    od = v["fresh_dir"]("setm-other")
    oa = s.publish(od, "other", roots=[s.root()], packages=tool())["1"]
    s.value(st, "repo", "add", "other", str(od), "--root-sha256", oa)
    s.value(st, "repo", "remove", "other")
    listed = json.loads((st / "repositories/list.json").read_text())
    kept = listed["retained"]
    assert [r["name"] for r in kept] == ["other"], listed
    s.value(st, "repo", "set-mirrors", "sm", "--mirror", m1.url)
    listed = json.loads((st / "repositories/list.json").read_text())
    assert listed["format"] == 2 and listed["retained"] == kept, listed
    # A state that does not load: the mirrors still change, the state is not
    # touched (no way around a refused or damaged state), and the row says so.
    entry = [e for e in listed["repositories"] if e["name"] == "sm"][0]
    state_file = st / "repositories" / (entry["state"] + ".json")
    good = state_file.read_bytes()
    state_file.write_bytes(good[: len(good) // 2])
    changed = s.value(st, "repo", "set-mirrors", "sm", "--mirror", stale.url)
    assert changed["repository"]["status"] != "ok" and state_file.read_bytes() == good[: len(good) // 2], changed
    state_file.write_bytes(good)
    assert row(st)["mirrors"] == [stale.url + "/"]
    # Error and SIGKILL at each checkpoint: the list has the old or the new mirrors.
    base = s.state("setm-matrix-base")
    s.value(base, "repo", "add", "sm", m1.url, "--root-sha256", anchor)
    baseline = v["fresh_dir"]("setm-matrix-baseline")
    shutil.copytree(base, baseline, symlinks=True)
    work = s.base / "setm-matrix-work"

    def reset():
        if work.exists():
            shutil.rmtree(work)
        shutil.copytree(baseline, work, symlinks=True)
    reset()
    calibration = s.spam(work, "repo", "set-mirrors", "sm", "--mirror", stale.url, executable=v["fault"])
    steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
    assert [l.split()[-1] for l in steps] == ["locked", "repo-list-written", "before-commit", "committed", "commit-synced"], steps
    for number in range(1, len(steps) + 1):
        for killed in (False, True):
            reset()
            injected = dict(v["env"], SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
            s.spam(work, "repo", "set-mirrors", "sm", "--mirror", stale.url, executable=v["fault"],
                   status=-9 if killed else 1, environment=injected)
            listed = s.value(work, "repo", "list")[0]
            assert listed["mirrors"] in ([], [stale.url + "/"]) and listed["versions"]["timestamp"] == 3, (number, killed, listed)
            assert s.value(work, "check")["ok"] and not v["tmp_leftovers"](work), (number, killed)
            s.value(work, "repo", "set-mirrors", "sm", "--mirror", stale.url)
            assert s.value(work, "repo", "list")[0]["mirrors"] == [stale.url + "/"]
    v["matrix"].append(f"repo set-mirrors: validation, state kept (replayed release 1 refused), retained states kept, "
                       f"a state that does not load untouched, {len(steps)} checkpoints x error/SIGKILL")
    readd(v)


def readd(v):
    """#124 with D-118: a repository removed and added again with the same name and
    root fingerprint resumes from its retained state; its mirrors are the ones
    given to the new `repo add` (nothing about mirrors is retained). A cached
    archive that fails its check is deleted by a committing install and fetched
    again over HTTP, under the same scheduling and per-file limit; a dry run leaves
    it."""
    s, serve, tool, row = v["s"], v["serve"], v["tool"], v["row"]
    d = v["fresh_dir"]("readd")
    anchor = s.publish(d, "ra", roots=[s.root()], packages=tool())["1"]
    main, a, b = serve(d), serve(d), serve(d)
    st = s.state("readd")
    s.value(st, "repo", "add", "ra", main.url, "--root-sha256", anchor, "--mirror", a.url)
    s.value(st, "repo", "remove", "ra")
    again = s.value(st, "repo", "add", "ra", main.url, "--root-sha256", anchor, "--mirror", b.url)
    assert again["resumed"] and again["repository"]["mirrors"] == [b.url + "/"], again
    again = s.value(st, "repo", "remove", "ra")
    again = s.value(st, "repo", "add", "ra", main.url, "--root-sha256", anchor)
    assert again["resumed"] and again["repository"]["mirrors"] == [], again
    # A stale cached archive.
    s.value(st, "install", "tool")
    s.value(st, "remove", "tool@1.0.0")
    cached = list((st / "cache").iterdir())
    assert len(cached) == 1, cached
    data = bytearray(cached[0].read_bytes())
    data[len(data) // 2] ^= 1
    cached[0].write_bytes(bytes(data))
    main.clear()
    s.value(st, "install", "tool", "--dry-run")
    assert cached[0].read_bytes() == bytes(data) and [p for p in main.paths() if p.startswith("/p/")], main.paths()
    # The download fails: nothing is installed; the stale file is gone.
    main.clear()
    main.rule("/p/", "status", 503)
    error = s.error(st, "install", "tool")
    assert error["code"] == "fetch" and not cached[0].exists() and s.names(st) == set(), (error, s.names(st))
    main.clear()
    s.value(st, "install", "tool")
    assert ("tool", "1.0.0") in s.names(st) and main.paths().count("/p/tool.slpkg") == 1, main.paths()
    v["matrix"].append("re-add keeps the state and takes the new mirrors; a stale cached archive fetched again over HTTP")


# ------------------------------------------------------------------ #124: repo remove --forget
def forget_http(v):
    """#124's `repo remove --forget NAME` (owners' answer 166.b) of an HTTP
    repository: its list entry goes with its URL, mirrors and `ca`, every state
    file of that name is deleted, another repository is untouched, no server is
    asked, and a later `repo add` starts fresh with only the mirrors it gives. A
    removed (remembered) HTTP repository is forgotten the same way."""
    s, serve, tool = v["s"], v["serve"], v["tool"]
    d = v["fresh_dir"]("forget-http")
    anchor = s.publish(d, "fh", roots=[s.root()], packages=tool())["1"]
    main, m1, m2 = serve(d), serve(d), serve(d)
    ld = v["fresh_dir"]("forget-local")
    la = s.publish(ld, "lc", roots=[s.root()], packages=tool())["1"]
    st = s.state("forget-http")
    s.value(st, "repo", "add", "fh", main.url, "--root-sha256", anchor, "--mirror", m1.url)
    s.value(st, "repo", "add", "lc", str(ld), "--root-sha256", la)

    def listing():
        return json.loads((st / "repositories/list.json").read_text())

    def state_files():
        return sorted(p.name for p in (st / "repositories").iterdir() if p.name.startswith("s-"))

    local = [e for e in listing()["repositories"] if e["name"] == "lc"][0]
    for srv in (main, m1, m2):
        srv.clear()
    out = s.value(st, "repo", "remove", "--forget", "fh")
    assert out["removed"] and out["forgotten"] == 0 and not out["retained"], out
    listed = listing()
    assert listed["format"] == 2 and listed["repositories"] == [local] and listed["retained"] == [], listed
    assert state_files() == [local["state"] + ".json"], state_files()
    assert main.paths() == [] and m1.paths() == [] and m2.paths() == [], (main.paths(), m1.paths())
    again = s.value(st, "repo", "add", "fh", main.url, "--root-sha256", anchor, "--mirror", m2.url)
    assert not again["resumed"] and again["repository"]["mirrors"] == [m2.url + "/"], again
    # Removed, so remembered with its state; then forgotten.
    s.value(st, "repo", "remove", "fh")
    assert [r["name"] for r in listing()["retained"]] == ["fh"], listing()
    out = s.value(st, "repo", "remove", "--forget", "fh")
    assert not out["removed"] and out["forgotten"] == 1, out
    listed = listing()
    assert listed["repositories"] == [local] and listed["retained"] == [], listed
    assert state_files() == [local["state"] + ".json"], state_files()
    v["matrix"].append("repo remove --forget of an HTTP repository: configured and remembered, mirrors gone, "
                       "no request, added again fresh")


# ------------------------------------------------------------------ owners: as built
def as_built(v):
    """The answers that keep what was built, each pinned by a named test."""
    s, serve, tool, row, invoke = v["s"], v["serve"], v["tool"], v["row"], v["invoke"]
    k = v
    from runpy import run_path
    helpers = run_path(str(k["root"] / "scripts/tests/spam-profiles-test.py"))
    held, release = helpers["held"], helpers["release"]
    d = v["fresh_dir"]("built")
    anchor = s.publish(d, "bt", roots=[s.root()], packages=tool())["1"]
    srv = serve(d)
    st = s.state("built")
    s.value(st, "repo", "add", "bt", srv.url, "--root-sha256", anchor)
    names = []
    # as-built:lock — the scope lock is held while archives download.
    proc = held(s.c, ["install", "tool", "--json", "--root", st], "download-started")
    try:
        assert s.error(st, "install", "tool")["code"] == "busy"
        assert s.error(st, "update")["code"] == "busy"
        assert [r["name"] for r in s.value(st, "repo", "list")] == ["bt"]
    finally:
        status, _, err = release(proc)
    assert status == 0, err
    names.append("lock")
    s.value(st, "remove", "tool@1.0.0")
    shutil.rmtree(st / "cache")
    # as-built:redirects-not-remembered — the next fetch asks the original path.
    srv.clear()
    srv.rule("/p/tool.slpkg", "redirect", "/p/moved.slpkg", times=1)
    srv.rule("/p/moved.slpkg", "serve", "p/tool.slpkg")
    s.value(st, "install", "tool", "--dry-run")
    s.value(st, "install", "tool", "--dry-run")
    assert [p for p in srv.paths() if p.startswith("/p/")] == ["/p/tool.slpkg", "/p/moved.slpkg", "/p/tool.slpkg"], srv.paths()
    names.append("redirects-not-remembered")
    # as-built:dry-run-downloads — a dry run fetches the archive and caches nothing.
    assert not (st / "cache").exists()
    names.append("dry-run-downloads")
    # as-built:proxies-ignored — proxy variables point at a server that would see
    # any request; it sees none.
    proxy = serve(s.base)
    proxied = dict(v["env"], http_proxy=proxy.url, HTTP_PROXY=proxy.url, all_proxy=proxy.url)
    s.spam(st, "install", "tool", environment=proxied)
    assert proxy.paths() == [], proxy.paths()
    names.append("proxies-ignored")
    # as-built:sequential-update — `spam update` contacts repositories one after
    # another: two repositories on one server, never two requests at once.
    d2 = v["fresh_dir"]("built2")
    anchor2 = s.publish(d2, "bt2", roots=[s.root()], packages=tool("2.0.0"))["1"]
    both = serve(s.base)
    st2 = s.state("built-seq")
    s.value(st2, "repo", "add", "bt", f"{both.url}/built", "--root-sha256", anchor)
    s.value(st2, "repo", "add", "bt2", f"{both.url}/built2", "--root-sha256", anchor2)
    both.clear()
    both.rule("/", "delay", 0.2)
    assert [r["last_update"] for r in s.value(st2, "update")] == ["ok", "ok"]
    assert both.peak == 1 and len(both.paths()) >= 4, (both.peak, both.paths())
    names.append("sequential-update")
    # as-built:redirect-to-private — loopback must be explicitly configured.
    both.clear()
    srv.clear()
    both.rule("/built/repository.json", "redirect", f"http://127.0.0.1:{srv.port}/repository.json", times=1)
    assert "unconfigured origin" in s.error(st2, "update", "bt")["message"]
    assert not srv.paths(), srv.paths()
    s.value(st2, "repo", "set-mirrors", "bt", "--mirror", srv.url)
    both.rule("/built/repository.json", "redirect", f"http://127.0.0.1:{srv.port}/repository.json", times=1)
    assert [r["last_update"] for r in s.value(st2, "update", "bt")] == ["ok"]
    assert srv.paths()[-1] == "/repository.json", srv.paths()
    names.append("redirect-to-private")
    # as-built:no-metadata-progress — an update on a terminal draws nothing.
    s.publish(d, "bt", packages=tool(), version=2)
    master, slave = pty.openpty()
    try:
        result = invoke(["update", "--root", st], add_root=False, stderr=slave)
    finally:
        os.close(slave)
    shown = b""
    while True:
        try:
            chunk = os.read(master, 65536)
        except OSError:
            break
        if not chunk:
            break
        shown += chunk
    os.close(master)
    assert result.returncode == 0 and shown == b"", (result, shown)
    assert row(st)["versions"]["timestamp"] == 2
    names.append("no-metadata-progress")
    # as-built:http-only-mirrors, duplicates-refused, numeric-addresses: basics()
    # and the unit tests; as-built:interrupted-not-kept: misbehaviour();
    # as-built:no-further-download: stop_after_failure(); as-built:unpinned-never-
    # resumed: splice(); as-built:progress: progress().
    v["matrix"].append("as built (named): " + ", ".join(names))


# ------------------------------------------------------------------ D-132: configured limits
def configured_limits(v):
    """Owners' answer 174.b (D-132): the per-attempt limits come from the
    configuration files. Without --root (the user scope under a test HOME;
    `--user`, also as root), with spam-fault reading SPAM_TEST_SYSTEM_CONFIG in
    place of /etc/spam/config.toml and no SPAM_TEST_HTTP_LIMITS. Each pair shows
    the same slow server refused under a small configured limit and accepted
    under a larger one: the first request held back 1.5 s (idle limit) or one
    file sent in 20 pieces over 2 s (attempt limit), for repo add, update and
    install; the system file applies to a user-scope command, the user file wins,
    and with --root no file is read."""
    s, serve, tool, invoke, fault = v["s"], v["serve"], v["tool"], v["invoke"], v["fault"]
    d = v["fresh_dir"]("configured")
    anchor = s.publish(d, "cf", roots=[s.root()], packages=tool())["1"]
    srv = serve(d)
    base = v["fresh_dir"]("configured-host")
    home = base / "home"
    home.mkdir(parents=True, mode=0o700)
    (base / "etc").mkdir(mode=0o755)
    system = base / "etc/spam/config.toml"
    environment = dict(v["env"], HOME=str(home), SPAM_TEST_SYSTEM_CONFIG=str(system))
    environment.pop("SPAM_TEST_HTTP_LIMITS", None)
    user_file = home / ".config/spam/config.toml"
    took = {}

    def run(*args, status=0, root=None):
        where = ["--root", str(root)] if root else ["--user"]
        r = invoke([*args, *where, "--json"], executable=fault, environment=environment, status=status, add_root=False)
        return json.loads(r.stdout) if status == 0 else v["fault_error"](r)

    def write(path, text):
        path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        path.write_text(text)
        path.chmod(0o600)

    def add(label, status, root=None, keep=False):
        srv.clear()
        srv.rule("/", *slow, times=1)
        started = time.monotonic()
        result = run("repo", "add", "cf", srv.url, "--root-sha256", anchor, status=status, root=root)
        took[label] = time.monotonic() - started
        if status == 0 and not root and not keep:
            run("repo", "remove", "--forget", "cf")
        return result

    # The idle limit: the first request waits 1.5 s before its answer.
    slow = ("delay", 1.5)
    add("defaults", 0)
    assert took["defaults"] >= 1.5, took
    system.parent.mkdir(mode=0o755)
    system.write_text("[download]\nidle_timeout_ms = 500\n")
    system.chmod(0o644)
    error = add("system idle 500 ms", 1)
    assert "no data received in time" in error["message"] and took["system idle 500 ms"] < 1.45, (error, took)
    shown = run("config")
    assert [r["source"] for r in shown["settings"]] == ["default", "system", "default"], shown
    run("config", "set", "download.idle_timeout_ms", "3000")
    assert run("config")["settings"][1] == {"key": "download.idle_timeout_ms", "value": 3000, "source": "user", "default": 30000}
    add("user idle 3000 ms over system 500 ms", 0)
    # With --root no configuration file is read: the default 30 s applies.
    write(user_file, "[download]\nidle_timeout_ms = 500\n")
    add("--root, files say 500 ms", 0, root=base / "state-root")
    error = add("user idle 500 ms", 1)
    assert "no data received in time" in error["message"], error
    # The attempt limit: one file in 20 pieces over 2 s (a byte every 0.1 s).
    slow = ("dripall", 2.0)
    write(user_file, "[download]\nattempt_timeout_ms = 800\n")
    error = add("attempt 800 ms", 1)
    # With one server there is no separate per-file deadline beyond the attempt's
    # own total limit (D-118, issue #182): the attempt limit ends the file at 0.8 s
    # and is reported as the attempt limit, not as an overall limit over servers.
    assert "download took too long" in error["message"] \
        and "overall limit" not in error["message"] \
        and took["attempt 800 ms"] < 1.5, (error, took)
    run("config", "set", "download.attempt_timeout_ms", "6000")
    add("attempt 6000 ms", 0, keep=True)
    assert took["attempt 6000 ms"] >= 2.0, took
    # update and install read the files too.
    s.publish(d, "cf", packages=tool("1.1.0"), version=2)
    write(user_file, "[download]\nidle_timeout_ms = 500\n")
    srv.clear()
    srv.rule("/repository.json", "delay", 1.5, times=1)
    run("update", status=1)
    assert run("repo", "list")[0]["last_update"] == "transport:timestamp:net-timeout", run("repo", "list")
    run("config", "set", "download.idle_timeout_ms", "3000")
    srv.clear()
    srv.rule("/repository.json", "delay", 1.5, times=1)
    assert run("update")[0]["last_update"] == "ok"
    write(user_file, "[download]\nidle_timeout_ms = 500\n")
    srv.clear()
    srv.rule("/p/", "delay", 1.5, times=1)
    error = run("install", "tool", status=1)
    assert error["code"] == "fetch" and "no data received in time" in error["message"], error
    run("config", "set", "download.idle_timeout_ms", "3000")
    srv.clear()
    srv.rule("/p/", "delay", 1.5, times=1)
    installed = run("install", "tool")
    assert installed["changed"], installed
    # upgrade and import (Stage 8 #12 parts 2 and 3) fetch archives as install
    # does, so the configured limits apply to them too.
    s.publish(d, "cf", packages=tool("1.2.0"), version=3)
    assert run("update")[0]["last_update"] == "ok"
    write(user_file, "[download]\nidle_timeout_ms = 500\n")
    srv.clear()
    srv.rule("/p/", "delay", 1.5, times=1)
    error = run("upgrade", "tool", status=1)
    assert error["code"] == "fetch" and "no data received in time" in error["message"], error
    run("config", "set", "download.idle_timeout_ms", "3000")
    srv.clear()
    srv.rule("/p/", "delay", 1.5, times=1)
    upgraded = run("upgrade", "tool")
    assert upgraded["changed"] and [u["to"] for u in upgraded["upgrades"]] == ["1.2.0"], upgraded
    listing = base / "exported"
    run("export", str(listing))
    run("profile", "create", "imported")
    # The upgrade left the archive in the cache; import must fetch it.
    run("cache", "clean", "--yes")
    write(user_file, "[download]\nidle_timeout_ms = 500\n")
    srv.clear()
    srv.rule("/p/", "delay", 1.5, times=1)
    error = run("import", str(listing), "--profile", "imported", status=1)
    assert error["code"] == "fetch" and "no data received in time" in error["message"], error
    run("config", "set", "download.idle_timeout_ms", "3000")
    srv.clear()
    srv.rule("/p/", "delay", 1.5, times=1)
    assert run("import", str(listing), "--profile", "imported")["changed"]
    # A broken file refuses the downloading commands before any request.
    write(user_file, "[download]\nidle_timeout_ms = 0\n")
    srv.clear()
    for args in (["update"], ["install", "tool@1.0.0"], ["repo", "add", "late", srv.url, "--root-sha256", anchor],
                 ["upgrade"], ["import", str(listing), "--profile", "imported"]):
        error = run(*args, status=1)
        assert error["code"] == "invalid" and f"{user_file}:2:" in error["message"], (args, error)
    assert srv.requests() == [], srv.requests()
    v["matrix"].append("configured per-attempt limits (D-132), both ways: " + ", ".join(f"{k} {t:.1f} s" for k, t in took.items())
                       + "; update, install, upgrade and import too; a broken file refuses before any request")
