#!/usr/bin/env python3
"""Stage 8 #13 part 4 (D-117): proves that the production sloptls library has none of
the test hooks.

The test-only public items are listed twice: in MANIFEST below (what must never be in
the production library) and from the source (sloptls/src: the module `hooks` and each
public item in it, and each public function or method elsewhere whose attribute
mentions `sloptls_test_hooks`). Every item found in the source must be in the
manifest, and for every manifest item a small probe crate that uses it is compiled
(metadata only) against the hooks rlib, where it must compile, and against the
production rlib, where it must fail with an error naming the item. So an item whose
gate is removed or weakened (still in the manifest) fails the check, and a new gated
item cannot be left out of it. A control probe using a production item must compile
against both, so a broken setup cannot pass. Items that are not public (fields,
private functions, enum variants of crate-private types) cannot be named outside the
crate and are listed for the record.

Usage: sloptls-hooks-probe.py BUILD PRODUCTION-RLIB HOOKS-RLIB SLOPLIBC-RLIB LIBDIR
(RUSTC and RUSTFLAGS from the environment). Writes build/test/hooks-probe/ and a
report; exit 0 on PASS, 1 on FAIL. Compiles only; runs nothing.
"""

import os
import re
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "sloptls", "src")
CFG = "sloptls_test_hooks"

# (kind, path): every public item that exists only in the test-hooks build.
MANIFEST = [
    ("module", "sloptls::hooks"),
    ("type", "sloptls::hooks::RandomFailure"),
    ("type", "sloptls::hooks::Random"),
    ("type", "sloptls::hooks::SignatureCheck"),
    ("type", "sloptls::hooks::TestVerify"),
    ("type", "sloptls::hooks::Replay"),
    ("value", "sloptls::Client::with_random"),
    ("value", "sloptls::Client::with_test_verify"),
    ("value", "sloptls::Client::replay"),
    ("value", "sloptls::Client::log"),
    ("value", "sloptls::record::Protection::set_sequence"),
    ("value", "sloptls::record::Protection::keys"),
    ("value", "sloptls::record::Protection::fail_next_seal"),
    ("value", "sloptls::record::Protection::grew_with_plaintext"),
    ("value", "sloptls::Client::write_protection"),
    ("value", "sloptls::Client::read_protection"),
    ("value", "sloptls::Client::buffer_capacities"),
]


def module_path(path):
    rel = os.path.relpath(path, SRC)[:-3].split(os.sep)
    if rel[-1] in ("lib", "mod"):
        rel = rel[:-1]
    return "::".join(["sloptls"] + rel)


def gated_items():
    """(path expression, description) of every public gated item; private gated
    items as descriptions only."""
    public, private = [], []
    for dirpath, _, files in sorted(os.walk(SRC)):
        for name in sorted(files):
            if not name.endswith(".rs"):
                continue
            path = os.path.join(dirpath, name)
            lines = open(path, encoding="utf-8").read().split("\n")
            mod = module_path(path)
            if name == "hooks.rs":
                # The whole module is gated (lib.rs); each public item in it.
                public.append(("module", "sloptls::hooks", "sloptls::hooks"))
                impl = None
                for line in lines:
                    m = re.match(r"^impl (\w+) \{", line)
                    if m:
                        impl = m.group(1)
                    if line == "}":
                        impl = None
                    m = re.match(r"^pub (?:struct|trait|type|enum) (\w+)", line)
                    if m:
                        public.append(("type", "sloptls::hooks::" + m.group(1), "hooks::" + m.group(1)))
                    m = re.match(r"^pub(?:\(crate\))? fn (\w+)", line)
                    if m and not line.startswith("pub(crate)"):
                        public.append(("value", "sloptls::hooks::" + m.group(1), "hooks::" + m.group(1)))
                    m = re.match(r"^    pub fn (\w+)", line)
                    if m and impl:
                        owner = "sloptls::Client" if impl == "Client" else "sloptls::hooks::" + impl
                        public.append(("value", owner + "::" + m.group(1), impl + "::" + m.group(1) + " (hooks.rs)"))
                continue
            impl = None
            for i, line in enumerate(lines):
                m = re.match(r"^impl(?:<[^>]*>)? (\w+)", line)
                if m:
                    impl = m.group(1)
                if not (line.strip().startswith("#[") and CFG in line):
                    continue
                nxt = lines[i + 1] if i + 1 < len(lines) else ""
                if nxt.strip() == "pub mod hooks;":
                    continue
                m = re.match(r"^\s*pub fn (\w+)", nxt)
                if m and impl:
                    owner = "sloptls::Client" if impl == "Client" else mod + "::" + impl
                    public.append(("value", owner + "::" + m.group(1), "%s::%s (%s)" % (impl, m.group(1), os.path.relpath(path, ROOT))))
                elif m:
                    public.append(("value", mod + "::" + m.group(1), "%s (%s)" % (m.group(1), os.path.relpath(path, ROOT))))
                else:
                    private.append("%s:%d: %s" % (os.path.relpath(path, ROOT), i + 2, nxt.strip()))
    return public, private


def probe_source(kind, path):
    use = {
        "module": "#[allow(unused_imports)] use %s as _probe;" % path,
        "type": "pub fn probe() { let _ = core::mem::size_of::<*const %s>(); }" % path,
        "value": "pub fn probe() { let _ = %s; }" % path,
    }[kind]
    if kind == "type" and path.endswith(("Random", "SignatureCheck")):
        # A trait or a type alias of a fn pointer: name it in a where-free position.
        use = "#[allow(unused_imports)] use %s as _Probe;" % path
    return "#![no_std]\nextern crate sloptls;\n%s\n" % use


def compile_probe(rustc, flags, src, rlib, sloplibc, libdir, out):
    os.makedirs(out, exist_ok=True)
    f = os.path.join(out, "probe.rs")
    with open(f, "w", encoding="utf-8") as fh:
        fh.write(src)
    cmd = [rustc] + flags + ["--crate-type", "rlib", "--crate-name", "probe",
                             "-L", "dependency=" + libdir, "--extern", "sloptls=" + rlib,
                             "--extern", "sloplibc=" + sloplibc, "--emit=metadata", "--out-dir", out, f]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.returncode, r.stdout


def main():
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    build, production, hooks, sloplibc, libdir = sys.argv[1:]
    rustc = os.environ.get("RUSTC", "rustc")
    flags = shlex.split(os.environ.get("RUSTFLAGS", ""))
    out = os.path.join(build, "test", "hooks-probe")
    report = []
    ok = True
    public, private = gated_items()
    manifest = set(MANIFEST)
    for kind, path, name in public:
        if (kind, path) not in manifest:
            report.append("FAIL: %s is compiled only with the test hooks but missing from MANIFEST in %s" % (name, os.path.relpath(__file__, ROOT)))
            ok = False
    found = {(k, p) for k, p, _ in public}
    for kind, path in MANIFEST:
        if (kind, path) not in found:
            report.append("note: %s (manifest) is not gated in the source any more; it must still be absent" % path)
    # Control: a production item compiles against both.
    control = probe_source("value", "sloptls::record::Protection::sequence")
    for label, rlib in (("production", production), ("hooks", hooks)):
        rc, text = compile_probe(rustc, flags, control, rlib, sloplibc, libdir, os.path.join(out, "control-" + label))
        if rc != 0:
            report.append("FAIL: control probe does not compile against the %s rlib:\n%s" % (label, text))
            ok = False
        else:
            report.append("ok: control probe (Protection::sequence) compiles against the %s rlib" % label)
    for i, (kind, path) in enumerate(MANIFEST):
        name = path
        src = probe_source(kind, path)
        rc_h, text_h = compile_probe(rustc, flags, src, hooks, sloplibc, libdir, os.path.join(out, "%d-hooks" % i))
        rc_p, text_p = compile_probe(rustc, flags, src, production, sloplibc, libdir, os.path.join(out, "%d-production" % i))
        leaf = path.split("::")[-1]
        named = re.search(r"error\[E0(?:425|433|432|412|599|405)\]", text_p) and leaf in text_p
        if rc_h != 0:
            report.append("FAIL: %s does not compile against the hooks rlib:\n%s" % (name, text_h))
            ok = False
        elif rc_p == 0:
            report.append("FAIL: %s compiles against the production rlib" % name)
            ok = False
        elif not named:
            report.append("FAIL: %s fails against the production rlib for another reason:\n%s" % (name, text_p))
            ok = False
        else:
            report.append("ok: %s: absent from the production rlib, present in the hooks rlib" % name)
    for p in private:
        report.append("not public (cannot be named outside the crate): %s" % p)
    os.makedirs(os.path.join(build, "reports"), exist_ok=True)
    path = os.path.join(build, "reports", "sloptls-hooks-probe.txt")
    with open(path, "w", encoding="utf-8") as fh:
        fh.write("\n".join(report) + "\n")
    verdict = "PASS" if ok else "FAIL"
    print("sloptls-hooks-probe: %s (%d test-only public items absent from the production rlib, %d gated in the source; %d private; report: %s)" % (verdict, len(MANIFEST), len(public), len(private), path))
    if not ok:
        for line in report:
            if line.startswith("FAIL"):
                print("    " + line, file=sys.stderr)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
