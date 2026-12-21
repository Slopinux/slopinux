#!/usr/bin/env python3
"""The slopcc build and its check (Stage 8 #14i, D-145, docs/slopcc/README.md §15): a build
made with slopcc, slopas, sloparc and slopld alone, as the owners' decision asks (D-095
item 24, batch 8 answer 292.a), and the proof of it taken from the build's outputs.

Usage:
  slopcc-build.py build DIR MAKEFILE TARGET --sources "SRC ..." --outputs "FILE ..."
                  --source-dirs "DIR ..." --tool slopcc=PATH --tool slopas=PATH --tool sloparc=PATH
                  --tool slopld=PATH [--name NAME] [VARIABLE=VALUE ...]
  slopcc-build.py verify DIR [--name NAME]
  slopcc-build.py compare DIR_A DIR_B [--name NAME] [--b-tools TOOLDIR]

build, in this order; any failure fails the build and nothing is written to DIR/.built:
  1. Hashes of every file below the source directories (--source-dirs: the directories
     of the repository the build reads, such as sloplibc/; not the rest of the tree, so
     that a write elsewhere, in an agent's worktree for instance, is no change of the
     build's sources; step 7 shows that the build reads nothing else) and of the four
     tools.
  2. DIR (an absolute path below build/), DIR.replay and DIR.src are removed. DIR/toolbin gets
     symbolic links to mkdir and the four tools: the build's whole PATH.
  3. make runs MAKEFILE's TARGET with its built-in rules off (-r), in an empty
     environment (PATH=DIR/toolbin, HOME=DIR, LC_ALL=C), in its own process group,
     with SHELL=scripts/slopcc-record.sh: every command make hands to a shell (every
     recipe line, every $(shell ...)) is appended to DIR/commands.rec before it runs.
     When make ends, whatever is left of its process group is killed.
  4. The same hashes again: the build changed no file of the source directories and no
     tool.
  5. DIR/toolbin is as step 2 made it, and from it `command -v` finds none of the
     forbidden names (FORBIDDEN, with a target prefix or a version) nor any program on
     this host's PATH with such a name, while it does find slopcc.
  6. Every recorded command is one of the fixed FORMS, read as shell words (the -S
     form with or without UBSAN, the two words of the project's UBSAN_FLAGS, directly
     after -S, for the instrumented builds of 14k; the form with them writes below
     DIR/obj/ubsan/ and only there, the form without never there): only the characters
     of SAFE, so no quoting, expansion, glob, redirection, pipe or second command; a
     program by its bare name; paths below DIR, or relative paths into the source tree.
     slopcc's options are -I DIR (in the source tree), -D and -U; the -S form may also
     take one -O0 or -O1, after -S and the UBSAN words (14l, D-151: the stage-2
     compiler of scripts/slopcc-stage2.mk, SLOPB_OPT=-O1). Each output is written by
     one command, and every input below DIR is
     the output of an earlier command (slopas reads slopcc's assembly, sloparc
     slopas's objects, slopld those objects and sloparc's archives). Every source of
     --sources is compiled and every file of --outputs is written.
  7. The replay: this program runs the recorded slopcc, slopas, sloparc and slopld
     commands itself (not through make or a shell), with the tools hashed in step 1,
     into DIR.replay, from DIR.src: a copy of the files below the source directories
     and of nothing else (a symbolic link below them fails the check). A file the
     build read anywhere else, by a relative path, an -I path or an #include, is not
     there, and the command fails; so every file the build reads is one steps 1 and 4
     hash. The makefile, read by make and not replayed, must be below a source
     directory too.
  8. Every file below DIR but commands.rec and toolbin/ is a regular file the replay
     wrote, with the same bytes (a link map after DIR.replay is read as DIR), and the
     replay wrote nothing DIR lacks. This is what carries the guarantee: an object
     swapped in, foreign assembly, a record entry deleted or added, a file written by
     make itself or by a program the record does not show, all leave DIR different
     from what slopcc's tools make from the sources.
  9. DIR/.built is written: the SHA-256 of every file of step 8. DIR.replay and DIR.src
     are removed.

verify: the files below DIR (as in step 8) are still those of DIR/.built, so that a
target using the build never trusts a stamp left from an earlier check.

compare (14m, D-152, docs/slopcc/README.md §19: stage 2 against stage 3): two checked
builds of the same makefile and target, A and B, the same byte for byte. In this order:
  1. both verify (as above);
  2. the same files below each (as in step 8: all but commands.rec, toolbin/ and
     .built), and each file of A has the bytes of B's file of the same path; in a link
     map each tree's own path is read as DIR first (a map names its inputs by path), in
     every other file nothing is changed;
  3. the two records hold the same commands in the same order, each tree's own path
     read as DIR: the same build ran; each record must hold at least one command, be
     NUL-terminated and have no empty command;
  4. with --b-tools TOOLDIR: B was made by the tools in TOOLDIR: B/toolbin/T is a
     symbolic link to TOOLDIR/T for each of slopcc, slopas, sloparc and slopld (the
     links step 2 of the build made, which step 5 checked); for stage 3, TOOLDIR is
     stage 2's bin/. The links of both toolbins are printed.

What the check cannot see is recorded in D-145: changes to a source made and undone
during the build that do not reach DIR, processes that leave make's process group,
a source that names a file outside the tree by an absolute path (#include "/...",
which the replay reads as the build did), and anything done with the rights to change
the host's own programs (root).
"""

import argparse
import concurrent.futures
import hashlib
import os
import re
import shutil
import signal
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RECORDER = os.path.join(HERE, "slopcc-record.sh")
SLOP_TOOLS = ("slopcc", "slopas", "sloparc", "slopld")
HOST_TOOLS = ("mkdir",)
# The rule: every name under which GCC, binutils or LLVM install a C compiler or
# preprocessor, an assembler, a linker, an archiver, or a program that writes object
# files, with any target prefix (x86_64-linux-gnu-, llvm-) and any version suffix (-16).
# The fixed forms of step 6 are the guard; these names are a second net for the PATH.
FORBIDDEN = ["gcc", "cc", "c89", "c99", "cpp", "as", "gas", "ld", "ar", "ranlib",
             "ld.bfd", "ld.gold", "ld.lld", "lld", "gold", "gcc-ar", "gcc-ranlib",
             "clang", "clang-cpp", "tcc", "g++", "c++", "cc1", "collect2", "llvm-mc",
             "llc", "objcopy"]
FORBIDDEN_RE = re.compile(r"^(?:[A-Za-z0-9_.+]+-)*(?:%s)(?:-[0-9][0-9.]*)?$" %
                          "|".join(re.escape(n) for n in FORBIDDEN))
SAFE = re.compile(r"^[A-Za-z0-9_./=+,:@%-]+$")
NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
# The fixed forms (step 6); see check_command for each one's arguments.
# The two words of the project's UBSAN_FLAGS, which the -S form takes for the
# instrumented builds (14k, D-150): both, in this order, directly after -S, or neither.
UBSAN = ["-fsanitize=undefined,float-cast-overflow", "-fsanitize-trap=all"]
FORMS = ("mkdir -p DIR...",
         "slopcc -S [%s] [-O0|-O1] OPTION... -o FILE.s SOURCE.c" % " ".join(UBSAN),
         "slopcc -E -P OPTION... -o FILE.s SOURCE.S",
         "slopas -o FILE.o FILE.s",
         "sloparc rcs FILE.a FILE.o...",
         "slopld -static -Map=FILE.map [--wrap=NAME]... -o FILE INPUT.o|INPUT.a...")

failures = []
NAME_PREFIX = ["slopcc-build"]


def say(msg):
    print("%s: %s" % (NAME_PREFIX[0], msg))


def fail(msg):
    failures.append(msg)
    say("FAIL: " + msg)


def forbidden(name):
    return bool(name) and FORBIDDEN_RE.match(name) is not None


def self_test():
    """The name matcher on names it must and must not take for a forbidden tool."""
    bad = ["gcc", "cc", "cpp", "as", "ld", "ar", "x86_64-linux-gnu-gcc-15",
           "x86_64-pc-linux-gnu-as", "ld.bfd", "llvm-ar", "gcc-ar", "cc1", "c99",
           "llvm-mc", "llc", "objcopy", "llvm-objcopy", "x86_64-linux-gnu-objcopy"]
    good = ["slopcc", "slopas", "sloparc", "slopld", "mkdir", "python3", "sh", "make",
            "readelf", "class", "alias", "ldd", "mc", "llvm-config"]
    for n in bad:
        if not forbidden(n):
            fail("self-test: the matcher misses %s" % n)
    for n in good:
        if forbidden(n):
            fail("self-test: the matcher takes %s for a forbidden tool" % n)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def tree_hashes(tools, source_dirs):
    """Step 1 and 4: every file below the source directories and the tools, by content."""
    out = {}
    for sd in source_dirs:
        for top, dirs, files in os.walk(os.path.join(ROOT, sd)):
            dirs.sort()
            for f in files:
                p = os.path.join(top, f)
                rel = os.path.relpath(p, ROOT)
                out[rel] = file_hash(p)
    for name, path in sorted(tools.items()):
        out["tool:" + name] = sha256(path)
    return out


def file_hash(p):
    try:
        if os.path.islink(p):
            return "link:" + os.readlink(p)
        if os.path.isfile(p):
            return sha256(p)
        return "special"
    except OSError as e:
        return "unreadable: %s" % e.strerror


def in_dir(p, d):
    return p.startswith(d + "/") and os.path.normpath(p) == p


def in_tree(p, want_dir):
    """A relative path into the source tree (not below build/ or .git), with no link."""
    if os.path.isabs(p) or os.path.normpath(p) != p or p.startswith(".."):
        return False
    top = p.split("/", 1)[0]
    if top in ("build", ".git"):
        return False
    full = os.path.join(ROOT, p)
    if os.path.realpath(full) != full:
        return False
    return os.path.isdir(full) if want_dir else os.path.isfile(full)


def shell_words(cmd):
    """The words of a recorded command, or None with the reason it is no plain command."""
    text = cmd.replace("\\\n", "")  # make passes a recipe's backslash-new-lines on
    for ch in text:
        if not (ch in " \t" or SAFE.match(ch)):
            return None, ("it holds %r, which is shell syntax, quoting, a glob, an "
                          "expansion or a second line" % ch)
    words = text.replace("\t", " ").split(" ")
    words = [w for w in words if w]
    if not words:
        return None, "it is empty"
    return words, None


class Build:
    def __init__(self, d, sources):
        self.d = d
        self.sources = set(sources)
        self.cmds = []          # (form, words, outputs, inputs)
        self.written = {}       # output -> producing form
        self.compiled = set()

    def output(self, path, form, cmd):
        if path in self.written:
            fail("%s is written twice: %s" % (path, cmd[:300]))
        self.written[path] = form

    def need(self, path, forms, cmd):
        if self.written.get(path) not in forms:
            fail("%s is not the output of an earlier %s command: %s" %
                 (path, " or ".join(forms), cmd[:300]))

    def check_command(self, cmd):
        """Step 6 for one recorded command; returns its form or None."""
        w, why = shell_words(cmd)
        if w is None:
            fail("a recorded command is none of the allowed forms (%s): %s" % (why, cmd[:300]))
            return None
        prog, args = w[0], w[1:]
        d = self.d
        if prog == "mkdir":
            if len(args) >= 2 and args[0] == "-p" and all(in_dir(a, d) for a in args[1:]):
                self.cmds.append(("mkdir", w))
                return "mkdir"
        elif prog == "slopcc":
            if args[:1] == ["-S"] and args[1:3] == UBSAN:
                mode, rest, ext = "slopcc -S UBSAN_FLAGS", args[3:], ".c"
            elif args[:1] == ["-S"]:
                mode, rest, ext = "slopcc -S", args[1:], ".c"
            elif args[:2] == ["-E", "-P"]:
                mode, rest, ext = "slopcc -E -P", args[2:], ".S"
            else:
                mode = None
            if mode in ("slopcc -S", "slopcc -S UBSAN_FLAGS") and rest[:1] in (["-O0"], ["-O1"]):
                rest = rest[1:]  # the optimisation level (14l): once, in this place
            if mode and len(rest) >= 3 and rest[-3] == "-o":
                opts, out, src = rest[:-3], rest[-2], rest[-1]
                bad = [o for o in opts if not self.option_ok(o)]
                if bad:
                    fail("slopcc option %s is not -I DIR (in the source tree), -D NAME"
                         "[=VALUE] or -U NAME (the -S form takes the sanitizer options %s "
                         "directly after -S, then one -O0 or -O1): %s" %
                         (bad[0], " ".join(UBSAN), cmd[:300]))
                    return None
                if not (in_dir(out, d) and out.endswith(".s")):
                    fail("slopcc writes %s, not a .s file below %s: %s" % (out, d, cmd[:300]))
                    return None
                # The UBSan objects are those below obj/ubsan/ (D-150 choice 12): the
                # form with UBSAN_FLAGS writes only there, the form without never does.
                below_ubsan = out.startswith(d + "/obj/ubsan/")
                if mode == "slopcc -S UBSAN_FLAGS" and not below_ubsan:
                    fail("slopcc -S with UBSAN_FLAGS writes %s, which is not below "
                         "%s/obj/ubsan/: %s" % (out, d, cmd[:300]))
                    return None
                if mode == "slopcc -S" and below_ubsan:
                    fail("slopcc -S without UBSAN_FLAGS writes %s below %s/obj/ubsan/, "
                         "where only the UBSan form writes: %s" % (out, d, cmd[:300]))
                    return None
                if not (src.endswith(ext) and src in self.sources and in_tree(src, False)):
                    fail("slopcc compiles %s, which is not a %s source of the build: %s" %
                         (src, ext, cmd[:300]))
                    return None
                self.output(out, "slopcc", cmd)
                self.compiled.add(src)
                self.cmds.append(("slopcc", w))
                return mode
        elif prog == "slopas":
            if len(args) == 3 and args[0] == "-o" and in_dir(args[1], d) and \
                    args[1].endswith(".o") and in_dir(args[2], d) and args[2].endswith(".s"):
                self.need(args[2], ["slopcc"], cmd)
                self.output(args[1], "slopas", cmd)
                self.cmds.append(("slopas", w))
                return "slopas"
        elif prog == "sloparc":
            if len(args) >= 3 and args[0] == "rcs" and in_dir(args[1], d) and \
                    args[1].endswith(".a") and \
                    all(in_dir(a, d) and a.endswith(".o") for a in args[2:]):
                for a in args[2:]:
                    self.need(a, ["slopas"], cmd)
                self.output(args[1], "sloparc", cmd)
                self.cmds.append(("sloparc", w))
                return "sloparc"
        elif prog == "slopld":
            # --wrap=NAME arguments only between -Map= and -o, NAME a C identifier.
            n = 2
            while n < len(args) and args[n].startswith("--wrap="):
                if NAME.match(args[n][len("--wrap="):]) is None:
                    fail("slopld option %s: the name is not a C identifier: %s" %
                         (args[n], cmd[:300]))
                    return None
                n += 1
            if len(args) >= n + 3 and args[0] == "-static" and \
                    args[1].startswith("-Map=") and args[n] == "-o":
                mp, out, ins = args[1][5:], args[n + 1], args[n + 2:]
                if in_dir(mp, d) and mp.endswith(".map") and in_dir(out, d) and \
                        all(in_dir(i, d) and i.endswith((".o", ".a")) for i in ins):
                    for i in ins:
                        self.need(i, ["slopas"] if i.endswith(".o") else ["sloparc"], cmd)
                    self.output(out, "slopld", cmd)
                    self.output(mp, "slopld", cmd)
                    self.cmds.append(("slopld", w))
                    return "slopld"
        note = " (%s is a forbidden name)" % prog if forbidden(os.path.basename(prog)) else ""
        fail("a recorded command is none of the allowed forms %s%s: %s" %
             ("; ".join(FORMS), note, cmd[:300]))
        return None

    @staticmethod
    def option_ok(o):
        if o.startswith("-I"):
            return in_tree(o[2:], True)
        if o.startswith("-D"):
            return NAME.match(o[2:].split("=", 1)[0]) is not None
        if o.startswith("-U"):
            return NAME.match(o[2:]) is not None
        return False


def probe(toolbin, name):
    p = subprocess.run(["/bin/sh", "-c", 'command -v "$1"', "sh", name],
                       env={"PATH": toolbin}, stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL)
    return p.returncode == 0, p.stdout.decode("utf-8", "replace").strip()


def check_environment(d, links):
    """Step 5."""
    toolbin = os.path.join(d, "toolbin")
    try:
        names = set(os.listdir(toolbin))
    except OSError as e:
        fail("cannot read %s: %s" % (toolbin, e))
        return
    if names != set(links):
        fail("toolbin holds %s, expected %s" % (sorted(names), sorted(links)))
    for n in sorted(names & set(links)):
        p = os.path.join(toolbin, n)
        if not os.path.islink(p) or os.readlink(p) != links[n]:
            fail("toolbin/%s is no longer the link to %s" % (n, links[n]))
        elif forbidden(os.path.basename(os.path.realpath(p))):
            fail("toolbin/%s leads to a forbidden tool %s" % (n, os.path.realpath(p)))
    candidates = set(FORBIDDEN)
    for p in os.environ.get("PATH", "").split(":"):
        if p and os.path.isdir(p):
            candidates.update(n for n in os.listdir(p) if forbidden(n))
    for n in sorted(candidates):
        ok, where = probe(toolbin, n)
        if ok:
            fail("the build's PATH finds %s (%s)" % (n, where))
    if not probe(toolbin, "slopcc")[0]:
        fail("the build's PATH does not find slopcc: the probe means nothing")
    say("environment: the build's PATH held only %s; %d forbidden names probed (the "
        "list and this host's programs of those names), none found there" %
        (" ".join(sorted(links)), len(candidates)))


def read_record_bytes(d, require_commands=False):
    """DIR/commands.rec's raw bytes, or None after a failure. With require_commands the
    record must hold at least one command; a nonempty record must be NUL-terminated."""
    path = os.path.join(d, "commands.rec")
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        fail("cannot read the record %s: %s" % (path, e))
        return None
    if not data:
        if require_commands:
            fail("%s is empty: the record holds no commands" % path)
            return None
        return data
    if not data.endswith(b"\0"):
        fail("%s does not end with a NUL byte" % path)
        return None
    if any(not command.strip() for command in data.split(b"\0")[:-1]):
        fail("%s holds an empty command" % path)
        return None
    return data


def read_record(d):
    data = read_record_bytes(d)
    if data is None:
        return []
    return [c.decode("utf-8", "replace") for c in data.split(b"\0")[:-1]]


def in_source_dirs(path, source_dirs):
    """A relative path into a source directory, or None."""
    full = os.path.normpath(path if os.path.isabs(path) else os.path.join(ROOT, path))
    rel = os.path.relpath(full, ROOT)
    if not in_tree(rel, False) or not any(rel.startswith(sd + "/") for sd in source_dirs):
        return None
    return rel


def source_copy(source_dirs, dst):
    """Step 7's source tree: a copy of the files below the source directories alone."""
    for sd in source_dirs:
        for top, dirs, files in os.walk(os.path.join(ROOT, sd)):
            for x in dirs + files:
                p = os.path.join(top, x)
                if os.path.islink(p):
                    fail("%s is a symbolic link below a source directory" %
                         os.path.relpath(p, ROOT))
            for f in files:
                p = os.path.join(top, f)
                if os.path.isfile(p) and not os.path.islink(p):
                    q = os.path.join(dst, os.path.relpath(p, ROOT))
                    os.makedirs(os.path.dirname(q), exist_ok=True)
                    shutil.copyfile(p, q)


def replay(b, tools, rd, src):
    """Step 7: the recorded tool commands again, run by this program, into rd, from src
    (a copy of the source directories alone), so a file the build read anywhere else is
    missing there and the command fails."""
    def mapped(words):
        return [x.replace(b.d + "/", rd + "/") for x in words]

    def run(words):
        argv = [tools[words[0]]] + mapped(words[1:])
        for a in argv[1:]:
            path = a[5:] if a.startswith("-Map=") else a
            if path.startswith(rd + "/"):
                os.makedirs(os.path.dirname(path), exist_ok=True)
        p = subprocess.run(argv, cwd=src, env={"PATH": "/nonexistent", "LC_ALL": "C"},
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if p.returncode != 0:
            return ("%s failed in the replay, which reads only a copy of the source "
                    "directories (a file read outside the source directories?): %s" %
                    (" ".join(words)[:300],
                     p.stdout.decode("utf-8", "replace")[:300]))
        return None

    os.makedirs(rd)
    jobs = os.cpu_count() or 1
    for phase in ("slopcc", "slopas"):
        todo = [w for form, w in b.cmds if form == phase]
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            for err in pool.map(run, todo):
                if err:
                    fail(err)
        if failures:
            return
    for form, w in b.cmds:
        if form in ("sloparc", "slopld"):
            err = run(w)
            if err:
                fail(err)
                return


def files_below(d, skip):
    """Every file below d but those of skip, as relative paths; links and other
    non-regular files fail."""
    out = []
    for top, dirs, files in os.walk(d):
        rtop = os.path.relpath(top, d)
        for x in sorted(dirs):
            rel = os.path.normpath(os.path.join(rtop, x))
            if os.path.islink(os.path.join(top, x)) and rel not in skip:
                fail("%s/%s is a symbolic link" % (d, rel))
        dirs[:] = sorted(x for x in dirs
                         if os.path.normpath(os.path.join(rtop, x)) not in skip and
                         not os.path.islink(os.path.join(top, x)))
        for f in sorted(files):
            rel = os.path.normpath(os.path.join(rtop, f))
            if rel in skip:
                continue
            p = os.path.join(top, f)
            if os.path.islink(p) or not os.path.isfile(p):
                fail("%s is not a regular file" % p)
                continue
            out.append(rel)
    return out


SKIP = {"commands.rec", "toolbin", ".built"}


def compare_trees(d, rd):
    """Step 8."""
    have = files_below(d, SKIP)
    made = set(files_below(rd, set()))
    for rel in have:
        if rel not in made:
            fail("%s/%s was not written by a recorded slopcc, slopas, sloparc or slopld "
                 "command (the replay does not make it)" % (d, rel))
            continue
        with open(os.path.join(d, rel), "rb") as f:
            mine = f.read()
        with open(os.path.join(rd, rel), "rb") as f:
            theirs = f.read()
        if rel.endswith(".map"):
            theirs = theirs.replace(rd.encode() + b"/", d.encode() + b"/")
        if mine != theirs:
            fail("%s/%s differs from what the recorded commands make of the sources" %
                 (d, rel))
    for rel in sorted(made - set(have)):
        fail("the replay makes %s, which the build's directory lacks" % rel)
    return have


def manifest(d, files):
    return "".join("%s  %s\n" % (sha256(os.path.join(d, rel)), rel) for rel in sorted(files))


def make_toolbin(d, tools):
    toolbin = os.path.join(d, "toolbin")
    os.makedirs(toolbin)
    links = {}
    for name in HOST_TOOLS:
        path = shutil.which(name)
        if not path or not os.path.isabs(path):
            raise SystemExit("%s: FAIL: build tool %s not found" % (NAME_PREFIX[0], name))
        links[name] = path
    links.update(tools)
    for name, path in links.items():
        os.symlink(path, os.path.join(toolbin, name))
    return links


def run_make(d, makefile, target, variables):
    """Step 3; returns make's exit status."""
    make = shutil.which("make")
    if not make:
        raise SystemExit("%s: FAIL: make not found" % NAME_PREFIX[0])
    rec = os.path.join(d, "commands.rec")
    open(rec, "wb").close()
    env = {"PATH": os.path.join(d, "toolbin"), "HOME": d, "LC_ALL": "C",
           "SLOPCC_BUILD_RECORD": rec}
    p = subprocess.Popen([make, "--no-print-directory", "-r", "-f", makefile,
                          "SHELL=" + RECORDER] + variables + [target],
                         cwd=ROOT, env=env, start_new_session=True)
    status = p.wait()
    try:
        os.killpg(p.pid, signal.SIGKILL)
    except (ProcessLookupError, PermissionError):
        pass
    return status


def cmd_build(a):
    d = os.path.abspath(a.dir)
    if not d.startswith(os.path.join(ROOT, "build") + "/") or os.path.normpath(d) != d:
        print("%s: DIR must be a path below %s/build, got %s" % (NAME_PREFIX[0], ROOT, a.dir))
        return 2
    tools = {}
    for t in a.tool:
        name, _, path = t.partition("=")
        if name not in SLOP_TOOLS or not os.path.isfile(path):
            print("%s: bad --tool %s" % (NAME_PREFIX[0], t))
            return 2
        tools[name] = os.path.abspath(path)
    if set(tools) != set(SLOP_TOOLS):
        print("%s: need --tool for each of %s" % (NAME_PREFIX[0], " ".join(SLOP_TOOLS)))
        return 2
    for v in a.variables:
        if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*=", v):
            print("%s: not VARIABLE=VALUE: %s" % (NAME_PREFIX[0], v))
            return 2
    sources = a.sources.split()
    outputs = [os.path.abspath(o) for o in a.outputs.split()]
    source_dirs = sorted(set(a.source_dirs.split()))
    for sd in source_dirs:
        if not in_tree(sd, True):
            print("%s: --source-dirs: %s is not a directory of the source tree" %
                  (NAME_PREFIX[0], sd))
            return 2
    makefile = os.path.relpath(os.path.abspath(a.makefile), ROOT)
    if in_source_dirs(makefile, source_dirs) is None:
        print("%s: the makefile %s is not below a source directory (%s)" %
              (NAME_PREFIX[0], a.makefile, " ".join(source_dirs)))
        return 2
    rd = d + ".replay"
    src = d + ".src"
    self_test()
    before = tree_hashes(tools, source_dirs)
    shutil.rmtree(d, ignore_errors=True)
    shutil.rmtree(rd, ignore_errors=True)
    shutil.rmtree(src, ignore_errors=True)
    links = make_toolbin(d, tools)
    status = run_make(d, os.path.abspath(a.makefile), a.target, a.variables)
    if status != 0:
        fail("make ended with status %d" % status)
    after = tree_hashes(tools, source_dirs)
    for rel in sorted(set(before) | set(after)):
        if before.get(rel) != after.get(rel):
            fail("the build changed %s" % rel)
    check_environment(d, links)
    cmds = read_record(d)
    b = Build(d, sources)
    counts = {}
    for c in cmds:
        form = b.check_command(c)
        if form:
            counts[form] = counts.get(form, 0) + 1
    for s in sorted(b.sources - b.compiled):
        fail("%s was not compiled" % s)
    for o in outputs:
        if o not in b.written:
            fail("%s was not written by a recorded command" % o)
    say("%d recorded commands: %s" %
        (len(cmds), ", ".join("%d %s" % (counts.get(f, 0), f) for f in
                              ("mkdir", "slopcc -S", "slopcc -S UBSAN_FLAGS", "slopcc -E -P",
                               "slopas", "sloparc", "slopld"))))
    say("source directories %s: %d files hashed and copied for the replay" %
        (" ".join(source_dirs), sum(1 for k in before if not k.startswith("tool:"))))
    if not failures:
        source_copy(source_dirs, src)
    if not failures:
        replay(b, tools, rd, src)
    if not failures:
        files = compare_trees(d, rd)
        if not failures:
            say("replay: all %d files below %s are what the recorded commands make of "
                "the sources, byte for byte" % (len(files), d))
    if failures:
        say("FAIL (%d problems)" % len(failures))
        return 1
    with open(os.path.join(d, ".built"), "w") as f:
        f.write(manifest(d, files))
    shutil.rmtree(rd)
    shutil.rmtree(src)
    say("PASS (built by slopcc, slopas, sloparc and slopld only: every command one of "
        "the fixed forms, every file reproduced by the replay)")
    return 0


def cmd_verify(a):
    d = os.path.abspath(a.dir)
    try:
        with open(os.path.join(d, ".built")) as f:
            want = f.read()
    except OSError:
        fail("%s/.built is missing: run the build and its check first" % d)
        return 1
    files = files_below(d, SKIP)
    if not failures and manifest(d, files) != want:
        fail("the files below %s are no longer those the check passed (%s/.built)" % (d, d))
    return 1 if failures else 0


def cmd_compare(a):
    da, db = os.path.abspath(a.dir), os.path.abspath(a.dir_b)
    for d in (da, db):
        a.dir = d
        if cmd_verify(a) != 0:
            return 1
    files_a, files_b = files_below(da, SKIP), files_below(db, SKIP)
    for rel in sorted(set(files_a) - set(files_b)):
        fail("%s/%s has no counterpart in %s" % (da, rel, db))
    for rel in sorted(set(files_b) - set(files_a)):
        fail("%s/%s has no counterpart in %s" % (db, rel, da))
    kinds = {}
    for rel in sorted(set(files_a) & set(files_b)):
        with open(os.path.join(da, rel), "rb") as f:
            mine = f.read()
        with open(os.path.join(db, rel), "rb") as f:
            theirs = f.read()
        kind = os.path.splitext(rel)[1] or "(no suffix)"
        if kind == ".map":
            mine = mine.replace(da.encode() + b"/", b"DIR/")
            theirs = theirs.replace(db.encode() + b"/", b"DIR/")
        if mine != theirs:
            at = next((i for i in range(min(len(mine), len(theirs)))
                       if mine[i] != theirs[i]), min(len(mine), len(theirs)))
            fail("%s differs between %s and %s (first at byte %d%s; sizes %d and %d)" %
                 (rel, da, db, at, ", the tree paths read as DIR" if kind == ".map" else "",
                  len(mine), len(theirs)))
        kinds[kind] = kinds.get(kind, 0) + 1
    recs = []
    for d in (da, db):
        data = read_record_bytes(d, True)
        if data is not None:
            recs.append(data.replace(d.encode() + b"/", b"DIR/").split(b"\0")[:-1])
    if len(recs) != 2:
        say("FAIL (%d problems)" % len(failures))
        return 1
    if recs[0] != recs[1]:
        n = next((i for i in range(min(len(recs[0]), len(recs[1])))
                  if recs[0][i] != recs[1][i]), min(len(recs[0]), len(recs[1])))
        fail("the records of %s and %s differ (%d and %d commands; first at command %d)" %
             (da, db, len(recs[0]), len(recs[1]), n + 1))
    for d in (da, db):
        links = []
        for t in SLOP_TOOLS:
            p = os.path.join(d, "toolbin", t)
            links.append("%s -> %s" % (t, os.readlink(p) if os.path.islink(p) else "(no link)"))
        say("%s was made by: %s" % (d, ", ".join(links)))
    if a.b_tools:
        tooldir = os.path.abspath(a.b_tools)
        for t in SLOP_TOOLS:
            p, want = os.path.join(db, "toolbin", t), os.path.join(tooldir, t)
            if not os.path.islink(p) or os.readlink(p) != want:
                fail("%s/toolbin/%s is not the link to %s: %s was not made by the tools "
                     "of %s" % (db, t, want, db, tooldir))
    if failures:
        say("FAIL (%d problems)" % len(failures))
        return 1
    say("PASS: %d files byte-identical (%s), the link maps after the tree paths; the "
        "same %d recorded commands%s" %
        (sum(kinds.values()), ", ".join("%d %s" % (kinds[k], k) for k in sorted(kinds)),
         len(recs[0]), "; %s made by the tools of %s" % (db, os.path.abspath(a.b_tools))
         if a.b_tools else ""))
    return 0


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("build", "verify", "compare"):
        print(__doc__.split("\n\n")[1])
        return 2
    ap = argparse.ArgumentParser(prog="slopcc-build.py " + sys.argv[1])
    ap.add_argument("dir")
    ap.add_argument("--name", default="slopcc-build")
    if sys.argv[1] == "compare":
        ap.add_argument("dir_b")
        ap.add_argument("--b-tools")
    if sys.argv[1] == "build":
        ap.add_argument("makefile")
        ap.add_argument("target")
        ap.add_argument("--sources", required=True)
        ap.add_argument("--outputs", required=True)
        ap.add_argument("--source-dirs", required=True)
        ap.add_argument("--tool", action="append", default=[])
        ap.add_argument("variables", nargs="*")
    a = ap.parse_intermixed_args(sys.argv[2:])
    NAME_PREFIX[0] = a.name
    return {"build": cmd_build, "verify": cmd_verify, "compare": cmd_compare}[sys.argv[1]](a)


if __name__ == "__main__":
    sys.exit(main())
