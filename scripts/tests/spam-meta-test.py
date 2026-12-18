"""Stage 8 #12 part 6 (D-137): metapackages, invoked only by the BUILD-confined
spam-core runner. A metapackage is an ordinary signed package with no files that
depends on others (owner answer 14, relayed by the project member who forwards
the owners' decisions, 2026-12-06). Through the real `spam`: building and
reading one, install with its dependencies as dependencies, list/info/files/
verify/owns/deps/rdeps/graph/check, remove leaving the dependencies to the
autoremove rules, explicit and protected dependencies kept, a metapackage of
metapackages, one with no dependencies, versions and `use`, and publishing one
with the real publisher commands and installing it by name from that
repository. Packages are made by spam-core-fixture (path `-` = no files).
Every path is under BUILD/test/spam-core.
"""
import json
import shutil
from runpy import run_path


def same(what, got, want):
    """Fail with the value actually seen."""
    assert got == want, f"{what}: got {got!r}, want {want!r}"


def test(c):
    run, value, package = c["run"], c["value"], c["package"]
    key, state, profile = c["key"], c["state"], c["profile"]

    def reset():
        if state.exists():
            shutil.rmtree(state)

    def install(p, *candidates, **kw):
        args = ["install", p, "--key", key]
        for candidate in candidates:
            args += ["--with", candidate]
        return value(*args, **kw)

    def reasons():
        return {p["name"]: p["reason"] for p in value("list")}

    def tree():
        top = profile / "current/tree"
        return sorted(str(p.relative_to(top)) for p in top.rglob("*"))

    def meta(name, version="1.0.0", dependency=""):
        return package(name, version, path="-", dependency=dependency)

    reset()
    tool = package("metatool")
    lib = package("metalib", path="lib/metalib")
    kit = meta("kit", dependency="metatool;metalib@>=1.0.0")

    # The archive has no files and no payload: 32 + index + 0 + 64 bytes.
    raw = kit.read_bytes()
    index_length = int.from_bytes(raw[16:24], "little")
    same("payload length", int.from_bytes(raw[24:32], "little"), 0)
    same("archive length", len(raw), 32 + index_length + 64)
    same("index files", json.loads(raw[32:32 + index_length])["files"], [])

    # Install: the metapackage is explicit, what it depends on is a dependency.
    plan = value("install", kit, "--with", tool, "--with", lib, "--key", key, "--dry-run")
    assert {p["name"] for p in plan["plan"]} == {"kit", "metatool", "metalib"}, plan
    same("current after a dry run", (profile / "current").exists(), False)
    same("install changed", install(kit, tool, lib)["changed"], True)
    same("reasons", reasons(), {"kit": "explicit", "metatool": "dependency", "metalib": "dependency"})
    same("tree", tree(), ["bin", "bin/metatool", "lib", "lib/metalib"])
    info = value("info", "kit")
    assert info["reason"] == "explicit" and info["version"] == "1.0.0", info
    same("files kit", value("files", "kit"), [])
    same("plain files kit", c["invoke"](["files", "kit"]).stdout, b"")
    same("verify kit", value("verify", "kit")["ok"], True)
    same("owns", value("owns", "bin/metatool"), ["metatool"])
    same("deps", value("deps", "kit"), ["metalib@1.0.0", "metatool@1.0.0"])
    same("rdeps", value("rdeps", "metatool"), ["kit@1.0.0"])
    graph = value("graph", "kit")
    assert {(e["from"], e["to"]) for e in graph["edges"]} == {
        ("kit@1.0.0", "metalib@1.0.0"), ("kit@1.0.0", "metatool@1.0.0")}, graph
    same("check", value("check")["ok"], True)
    # The dependencies cannot be removed while the metapackage needs them.
    refused = run("remove", "metatool", status=1)
    assert json.loads(refused.stderr)["error"]["code"] == "dependency", refused.stderr
    # Installing it again changes nothing.
    same("reinstall changed", install(kit)["changed"], False)

    # Remove: the dependencies stay until autoremove (D-089 rules).
    value("remove", "kit")
    same("reasons after remove", reasons(), {"metatool": "dependency", "metalib": "dependency"})
    same("tree after remove", tree(), ["bin", "bin/metatool", "lib", "lib/metalib"])
    preview = value("autoremove", "--dry-run")
    assert sorted(p["name"] for p in preview["plan"]) == ["metalib", "metatool"], preview
    value("autoremove")
    same("reasons after autoremove", reasons(), {})
    same("tree after autoremove", tree(), [])

    # A dependency the user installed explicitly first stays explicit, and a
    # protected one is kept by autoremove.
    install(tool)
    install(kit, lib)
    same("reasons", reasons(), {"kit": "explicit", "metatool": "explicit", "metalib": "dependency"})
    value("protect", "metalib")
    value("remove", "kit")
    same("autoremove of a protected one", value("autoremove")["changed"], False)
    same("reasons", reasons(), {"metatool": "explicit", "metalib": "dependency"})
    value("unprotect", "metalib")
    value("autoremove")
    same("reasons", reasons(), {"metatool": "explicit"})
    value("remove", "metatool")

    # A metapackage of metapackages; marking it a dependency makes the whole
    # set removable by autoremove.
    outer = meta("bigkit", dependency="kit")
    install(outer, kit, tool, lib)
    same("reasons", reasons(), {"bigkit": "explicit", "kit": "dependency", "metatool": "dependency",
                                "metalib": "dependency"})
    value("mark-dependency", "bigkit")
    value("autoremove")
    same("reasons", reasons(), {})
    same("tree", tree(), [])

    # A metapackage without dependencies installs and removes like any package.
    empty = meta("nothing")
    same("install changed", install(empty)["changed"], True)
    same("reasons", reasons(), {"nothing": "explicit"})
    same("verify nothing", value("verify", "nothing")["ok"], True)
    same("files nothing", value("files", "nothing"), [])
    same("tree", tree(), [])
    value("remove", "nothing")
    same("reasons", reasons(), {})

    # Versions: two versions of a metapackage with different dependencies.
    kit2 = meta("kit", "2.0.0", dependency="metatool")
    install(kit, tool, lib)
    install(kit2)
    same("versions", sorted(r["version"] for r in value("list", "kit")), ["1.0.0", "2.0.0"])
    aliases = {a["alias"] for a in value("versions", "kit")["aliases"]}
    assert {"kit@1.0.0", "kit@2.0.0"} <= aliases, f"aliases: got {aliases!r}"
    same("current", value("current", "kit")["version"], "2.0.0")
    value("use", "kit@1.0.0")
    same("current after use", value("current", "kit")["version"], "1.0.0")
    same("alias tree kit@2.0.0", (profile / "current/aliases/kit@2.0.0").is_dir(), True)
    value("remove", "kit@1.0.0")
    value("autoremove")
    same("reasons", reasons(), {"kit": "explicit", "metatool": "dependency"})
    value("remove", "kit")
    value("autoremove")
    same("reasons", reasons(), {})
    same("check", value("check")["ok"], True)

    # The user scope links the dependencies' programs into ~/.local/bin; the
    # metapackage has none. Only these packages are removed again (the HOME
    # scope keeps what earlier modules installed there).
    home_bin = c["home"] / ".local/bin"

    def user(*args):
        return json.loads(c["invoke"]([*args, "--json", "--user"], add_root=False).stdout)

    links_before = sorted(home_bin.iterdir()) if home_bin.exists() else []
    same("user install changed", user("install", kit, "--with", tool, "--with", lib, "--key", key)["changed"], True)
    same("~/.local/bin/metatool is a link", (home_bin / "metatool").is_symlink(), True)
    same("~/.local/bin/kit exists", (home_bin / "kit").exists(), False)
    same("user check", user("check")["ok"], True)
    user("remove", "kit")
    user("remove", "metatool")
    user("remove", "metalib")
    same("~/.local/bin", sorted(home_bin.iterdir()) if home_bin.exists() else [], links_before)

    # A repository built with the real publisher commands serves a metapackage;
    # install NAME takes it and its dependencies from there (D-114, D-116).
    publish = run_path(str(c["root"] / "scripts/tests/spam-publish-test.py"))
    p = publish["Pub"](c)
    directory = p.base / "meta-repo"
    digest = p.create(directory, name="meta")
    out = p.publish(directory, digest, [kit, tool, lib])
    same("committed", out["committed"], True)
    same("published", sorted(a["name"] for a in out["added"]), ["kit", "metalib", "metatool"])
    client = p.client("meta")
    added = p.cval(client, "repo", "add", "meta", directory, "--root-sha256", digest)
    same("repository packages", added["repository"]["packages"], 3)
    same("info name", p.cval(client, "info", "kit")["name"], "kit")
    same("install by name changed", p.cval(client, "install", "kit")["changed"], True)
    listed = {r["name"]: r["reason"] for r in p.cval(client, "list")}
    same("client reasons", listed, {"kit": "explicit", "metatool": "dependency", "metalib": "dependency"})
    top = client / "profiles/default/current/tree"
    same("client tree", sorted(str(f.relative_to(top)) for f in top.rglob("*")),
         ["bin", "bin/metatool", "lib", "lib/metalib"])
    p.cval(client, "remove", "kit")
    p.cval(client, "autoremove")
    same("client list", p.cval(client, "list"), [])
    same("client check", p.cval(client, "check")["ok"], True)
    c["matrix"].append("metapackages: install, remove, autoremove, versions and a published repository")
