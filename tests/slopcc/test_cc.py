#!/usr/bin/env python3
"""slopcc-cc-test: the command `cc`, which compiles and links in one step (slopcc-001,
docs/slopcc/README.md §21).

An installed tree is put together as the slopcc package has it (bin/, lib/, include/),
and cc is started through a symbolic link in another directory, as from a SPAM profile,
with an empty environment. Every case runs in a directory of its own on cc and on its
UBSan trap build, which must do the same, and states the exit status, the messages and
every file that is there afterwards; so a file left behind, or an output written by a
failed run, fails the case. The C library is also tried in a package of its own (D-261).
Programs are run, compared byte for byte with what the
separate commands make, and pass the ELF audit. The build tree's own cc, with the
files it finds there, is tried last.
"""

import os
import shutil
import signal
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
# The tools under test: build/bin's, or stage 2's with SLOPCC_TOOLS (14m, make
# slopcc-stage2-suites); the UBSan build of cc stays build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
CC_UBSAN = os.path.join(BUILD, "bin", "cc-ubsan")
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj/sloplibc/arch/x86_64/start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib/libsloplibc.a"))
WORK = os.path.join(BUILD, "test", "slopcc", "cc")
AUDIT = os.path.join(ROOT, os.environ.get("ELF_AUDIT", "scripts/elf-audit.py"))
TIMEOUT = 120

HELLO = '#include <stdio.h>\n\nint main(void)\n{\n    printf("hello, %d\\n", 42);\n    return 0;\n}\n'
MAIN = ('#include <stdio.h>\n#include "part.h"\nint twice(int);\nint main(void)\n{\n'
        '    printf("%d %d %d\\n", twice(PART), first(), VALUE);\n    return 3;\n}\n')
TWICE = '#include "../value.h"\n.globl twice\n.text\ntwice:\n    leal (%rdi,%rdi), %eax\n    addl $ADD, %eax\n    ret\n' \
        '.section .note.GNU-stack,"",@progbits\n'

checks = 0
failures = []


def check(ok, name, detail=""):
    global checks
    checks += 1
    if not ok:
        failures.append(name)
        print("slopcc-cc-test: %s: FAIL: %s" % (name, str(detail)[:4000]))


def run(argv, cwd, **kw):
    p = subprocess.run(argv, cwd=cwd, env={}, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=TIMEOUT, **kw)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def read(*path):
    with open(os.path.join(*path), "rb") as f:
        return f.read()


def write(directory, files):
    for name, text in files.items():
        path = os.path.join(directory, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)


def listing(directory):
    return sorted(os.path.relpath(os.path.join(top, n), directory)
                  for top, _, names in os.walk(directory) for n in names)


class Tree:
    """An installed slopcc package with the given cc, and a profile that links to it."""

    def __init__(self, name, cc):
        self.name = name
        self.root = os.path.join(WORK, name, "store")
        self.bin = os.path.join(self.root, "bin")
        os.makedirs(self.bin)
        os.makedirs(os.path.join(self.root, "lib"))
        for tool in ("slopcc", "slopas", "slopld", "sloparc"):
            shutil.copy2(os.path.join(TOOLS_DIR, tool), os.path.join(self.bin, tool))
        shutil.copy2(cc, os.path.join(self.bin, "cc"))
        shutil.copy2(START, os.path.join(self.root, "lib/start.o"))
        shutil.copy2(LIBC, os.path.join(self.root, "lib/libsloplibc.a"))
        shutil.copytree(os.path.join(ROOT, "sloplibc/include"), os.path.join(self.root, "include"))
        profile = os.path.join(WORK, name, "profile")
        os.makedirs(profile)
        self.cc = os.path.join(profile, "cc")
        os.symlink(os.path.join(self.bin, "cc"), self.cc)

    def tool(self, name):
        return os.path.join(self.bin, name)

    def case(self, name, files):
        directory = os.path.join(WORK, self.name, "cases", name)
        os.makedirs(directory)
        write(directory, files)
        return directory

    def expect(self, name, directory, args, status=0, says=(), new=(), **kw):
        """Runs cc: its status, nothing on standard output, every text of `says` in its
        messages (and no message without `says`), and exactly the files `new` more."""
        before = {f: read(directory, f) for f in listing(directory)}
        rc, out, err = run([self.cc] + args, directory, **kw)
        label = "%s (%s)" % (name, self.name)
        check(rc == status, label, "status %d, not %d: %s" % (rc, status, err))
        check(out == "", label, "standard output: " + out)
        check(all(s in err for s in says) and (bool(says) or err == ""), label,
              "messages %r, expected %r" % (err, says))
        after = listing(directory)
        check(after == sorted(set(before) | set(new)), label, "files %s" % after)
        check(all(read(directory, f) == data for f, data in before.items() if f not in new),
              label, "a file that was there changed")
        return err


def build_cases(t):
    """What cc builds, against the separate commands."""
    include = "-I" + os.path.join(t.root, "include")
    libc = [os.path.join(t.root, "lib/start.o"), os.path.join(t.root, "lib/libsloplibc.a")]

    def separately(name, directory, commands, objects, output):
        """slopcc and slopas commands, then the link of `objects`, which writes a map too
        (with whole paths, which the audit needs)."""
        objects = [os.path.join(directory, o) for o in objects]
        commands = commands + [["slopld", "-static", "-Map=want.map", "-o", "want"] + objects + libc]
        for words in commands:
            rc, _, err = run([t.tool(words[0])] + words[1:], directory)
            check(rc == 0, name, "%s: %s" % (words, err))
        check(read(directory, output) == read(directory, "want"), name,
              "not the bytes of the separate commands")
        p = subprocess.run([sys.executable, AUDIT, "--map", os.path.join(directory, "want.map"),
                            os.path.join(directory, output)], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=TIMEOUT)
        check(p.returncode == 0, name, "ELF audit: " + p.stdout.decode("utf-8", "replace"))

    for level in ([], ["-O0"], ["-O1"]):
        name = "hello" + "".join(level)
        d = t.case(name, {"hello.c": HELLO})
        t.expect(name, d, level + ["-o", "hello", "hello.c"], new=["hello"])
        check(run([os.path.join(d, "hello")], d) == (0, "hello, 42\n", ""), name, "wrong run")
        separately(name, d, [["slopcc", "-c", *level, include, "-o", "h.o", "hello.c"]], ["h.o"], "hello")

    d = t.case("default-output", {"hello.c": HELLO})
    t.expect("default-output", d, ["hello.c"], new=["a.out"])
    check(run([os.path.join(d, "a.out")], d)[1] == "hello, 42\n", "default-output", "wrong run")
    # an existing output is replaced
    t.expect("replaced-output", d, ["-O1", "hello.c"], new=["a.out"])

    # Several C files, two of one name, assembly source, an object and an archive, with
    # each option in both spellings.
    d = t.case("several", {
        "main.c": MAIN, "sub/part.c": "int first(void) { return 7; }\n",
        "sub/main.c": "extern int other;\nint keep(void) { return other; }\n",
        "sub/twice.S": TWICE, "value.h": "#define ADD 1\n", "inc/part.h": "int first(void);\n",
        "obj.c": "int other = 1;\n", "member.c": "int unused;\n"})
    t.expect("object", d, ["-c", "obj.c"], new=["obj.o"])
    t.expect("object", d, ["-c", "-o", "member.o", "member.c"], new=["member.o"])
    check(run([t.tool("sloparc"), "rcs", "lib.a", "member.o"], d)[0] == 0, "several", "sloparc")
    options = ["-I", "inc", "-DPART=5", "-D", "VALUE=1", "-UVALUE", "-U", "NONE", "-DVALUE=9"]
    t.expect("several", d, options + ["main.c", "sub/part.c", "obj.o", "-oprog", "sub/main.c",
                                      "sub/twice.S", "lib.a"], new=["prog"])
    check(run([os.path.join(d, "prog")], d) == (3, "11 7 9\n", ""), "several",
          run([os.path.join(d, "prog")], d))
    separately("several", d, [
        ["slopcc", "-c", *options, include, "-o", "1.o", "main.c"],
        ["slopcc", "-c", *options, include, "-o", "2.o", "sub/part.c"],
        ["slopcc", "-c", *options, include, "-o", "3.o", "sub/main.c"],
        ["slopcc", "-E", "-P", *options, include, "-o", "4.s", "sub/twice.S"],
        ["slopas", "-o", "4.o", "4.s"]], ["1.o", "2.o", "obj.o", "3.o", "4.o", "lib.a"], "prog")

    # The caller's -I directories come before the library's.
    d = t.case("include-order", {"hello.c": HELLO, "own/stdio.h":
                                 "int puts(const char *);\n#define printf(a, b) puts(\"own\")\n"})
    t.expect("include-order", d, ["-Iown", "-o", "hello", "hello.c"], new=["hello"])
    check(run([os.path.join(d, "hello")], d)[1] == "own\n", "include-order", "not the caller's header")

    # -c: one object for each file, the same as the tools'.
    d = t.case("compile-only", {"a.c": HELLO, "dir/b.c": "int b;\n", "dir/c.S": TWICE,
                                "value.h": "#define ADD 1\n"})
    t.expect("compile-only", d, ["-c", "a.c", "dir/b.c", "dir/c.S"], new=["a.o", "b.o", "c.o"])
    t.expect("compile-only", d, ["-c", "dir/c.S", "-o", "dir/named"], new=["dir/named"])
    for words in (["slopcc", "-c", include, "-o", "want.o", "a.c"],
                  ["slopcc", "-E", "-P", include, "-o", "c.s", "dir/c.S"],
                  ["slopas", "-o", "want-c.o", "c.s"]):
        check(run([t.tool(words[0])] + words[1:], d)[0] == 0, "compile-only", words)
    check(read(d, "a.o") == read(d, "want.o"), "compile-only", "a.o differs")
    check(read(d, "c.o") == read(d, "dir/named") == read(d, "want-c.o"), "compile-only", "c.o differs")

    # A caller that ignores SIGCHLD, which the kernel hands on through execve.
    d = t.case("sigchld", {"hello.c": HELLO, "bad.c": "int x = ;\n"})
    ignore = lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN)
    t.expect("sigchld", d, ["-o", "hello", "hello.c"], new=["hello"], preexec_fn=ignore)
    t.expect("sigchld", d, ["bad.c"], status=1, says=["bad.c:1:"], preexec_fn=ignore)


def error_cases(t):
    """Failures: the status, the message, no output and nothing left behind."""
    d = t.case("errors", {
        "good.c": HELLO, "bad.c": "int main(void) { return missing; }\n",
        "calls.c": "int nowhere(void);\nint main(void) { return nowhere(); }\n",
        "again.c": "int main(void) { return 0; }\n", "bad.S": "bogus %rax\n",
        "bad.o": "no object\n", "output": "an earlier output\n", "x/good.c": "int x;\n"})
    t.expect("compile-error", d, ["-o", "output", "bad.c"], status=1, says=["bad.c:1:", "missing"])
    t.expect("compile-error", d, ["-o", "output", "good.c", "bad.c", "calls.c"], status=1, says=["bad.c:1:"])
    t.expect("compile-error", d, ["-c", "bad.c"], status=1, says=["bad.c:1:"])
    t.expect("missing-source", d, ["none.c"], status=1, says=["none.c"])
    t.expect("assembly-error", d, ["bad.S"], status=1,
             says=["bogus", "cc: note: /proc/self/fd/", " is the preprocessed bad.S\n"])
    # slopcc's own usage status, not 1: the failing tool's status is cc's
    t.expect("tool-status", d, ["-D1x", "good.c"], status=2, says=["slopcc: -D needs a macro name"])

    err = t.expect("link-error", d, ["-o", "output", "calls.c"], status=1,
                   says=["slopld: error: /proc/self/fd/", "undefined symbol nowhere"])
    where = err.split("error: ")[-1].split(":")[0]
    check("cc: note: %s is the object of calls.c\n" % where in err, "link-error", err)
    err = t.expect("link-error", d, ["good.c", "again.c"], status=1, says=["multiple definition of main"])
    check(" is the object of good.c\n" in err and " is the object of again.c\n" in err, "link-error", err)
    t.expect("link-error", d, ["good.c", "bad.o"], status=1, says=["bad.o: not an ELF object"])
    t.expect("link-error", d, ["good.c", "none.a"], status=1, says=["none.a"])
    t.expect("no-directory", d, ["-o", "none/out", "good.c"], status=1, says=["none/out"])

    os.link(os.path.join(d, "good.c"), os.path.join(d, "hard"))
    os.symlink("good.c", os.path.join(d, "soft"))
    for output in ("good.c", "./good.c", "hard", "soft"):
        for more in ([], ["-c"]):
            t.expect("output-is-input", d, more + ["-o", output, "good.c"], status=1,
                     says=["cc: error: cannot write %s: it is the input good.c" % output])
    t.expect("same-object", d, ["-c", "good.c", "x/good.c"], status=1,
             says=["cc: error: good.c and x/good.c would both be written to good.o"])

    usage = "usage: cc [-c] "
    for option in ("-O2", "-O", "-Os", "-g", "-S", "-E", "-lm", "-L.", "-shared", "-static",
                   "-Wall", "-std=c17", "-pthread", "-", "--help", "-cx"):
        t.expect("unknown-option", d, [option, "good.c"], status=2,
                 says=["cc: unknown option: %s\n" % option, usage])
    for args, message in (
            ([], "no input files"), (["-c"], "no input files"),
            (["good.c", "-o"], "missing value for option: -o"),
            (["good.c", "-I"], "missing value for option: -I"),
            (["good.c", "-D", ""], "missing value for option: -D"),
            (["-o", "a", "-o", "b", "good.c"], "more than one -o: b"),
            (["good.s"], "not a .c, .S, .o or .a file: good.s"),
            (["good"], "not a .c, .S, .o or .a file: good"),
            ([""], "not a .c, .S, .o or .a file: "),
            (["a\x1b.x"], "not a .c, .S, .o or .a file: a\\x1b.x"),
            (["-c", "good.c", "bad.o"], "-c takes .c and .S files only: bad.o"),
            (["-c", "-o", "out", "good.c", "again.c"], "-c with -o takes one file: again.c")):
        t.expect("usage", d, args, status=2, says=["cc: %s\n" % message, usage])

    # A tool that is missing or dies: cc says which.
    d = t.case("tools", {"good.c": HELLO})
    linker = t.tool("slopld")
    os.rename(linker, linker + ".away")
    t.expect("missing-tool", d, ["good.c"], status=1, says=["cc: error: cannot run %s: " % linker])
    write(t.bin, {"slopld": "no program\n"})
    t.expect("broken-tool", d, ["good.c"], status=1, says=["cc: error: cannot run %s: " % linker])
    os.rename(linker + ".away", linker)


def library_cases(t):
    """Where cc finds the C library when it is not in the package of cc (D-261): the store
    objects slopcc/ and sloplibc/, and a profile TREE of links to both, as SPAM makes it."""
    top = os.path.join(WORK, t.name, "split")
    root, tree = os.path.join(top, "slopcc"), os.path.join(top, "tree")
    library = os.path.join(top, "object")
    include, lib = (os.path.join(library, n) for n in ("include", "lib"))
    shutil.copytree(t.bin, os.path.join(root, "bin"))
    for name in ("include", "lib"):
        shutil.copytree(os.path.join(t.root, name), os.path.join(library, name))
    for name in ("cc", *sorted(os.listdir(include)), *sorted(os.listdir(lib))):
        place = "bin" if name == "cc" else "lib" if name in os.listdir(lib) else "include"
        os.makedirs(os.path.join(tree, place), exist_ok=True)
        os.symlink(os.path.join(root if name == "cc" else library, place, name),
                   os.path.join(tree, place, name))
    os.makedirs(os.path.join(top, "user/bin"))
    os.symlink("../../tree/bin/cc", os.path.join(top, "user/bin/cc"))
    for path in (tree, root, library):
        os.chmod(path, 0o755)
    in_tree, by_user = os.path.join(tree, "bin/cc"), os.path.join(top, "user/bin/cc")
    direct, sibling = os.path.join(root, "bin/cc"), os.path.join(top, "sloplibc")

    want = t.case("library-want", {"hello.c": HELLO})
    t.expect("library-want", want, ["-o", "hello", "hello.c"], new=["hello"])
    t.expect("library-want", want, ["-c", "hello.c"], new=["hello.o"])
    own, count = t.cc, 0

    def attempt(name, cc, status=0, says=(), args=("-o", "hello", "hello.c")):
        nonlocal count
        count += 1
        d = t.case("library-%d" % count, {"hello.c": HELLO, "plain.c": "int x;\n"})
        output = args[args.index("-o") + 1] if "-o" in args else "hello.o"
        t.cc = cc if cc.startswith("/") else os.path.relpath(os.path.join(top, cc), d)
        err = t.expect(name, d, list(args), status=status, says=says, new=[] if status else [output])
        t.cc = own
        if not status and output != "plain.o":
            check(read(d, output) == read(want, output), name, "not what the one package gives")
        return err

    def broken(directory):
        """A library that no program can be linked with."""
        os.makedirs(os.path.join(directory, "lib"))
        for name in os.listdir(lib):
            write(directory, {"lib/" + name: "broken\n"})
        os.chmod(directory, 0o755)

    nothing = ["<stdio.h>", "cc: note: found no C library in %s," % root]
    attempt("library-none", direct, 1, nothing)
    attempt("library-none", direct, args=("-o", "plain.o", "-c", "plain.c"))
    # through the profile: its own link, a link to that one, and a relative path
    attempt("library-profile", in_tree)
    attempt("library-profile", in_tree, args=("-c", "hello.c"))
    attempt("library-profile", by_user)
    attempt("library-profile", "user/bin/cc")
    # A profile is not trusted if others can write to it, to its lib/ or to its include/, and
    # the message says which of them it was. (cc names it by its link: TREE/bin/..)
    refused = "cc: note: did not use the C library in %s: %s %s\n"
    writable = "can be written to by its group or by others"
    parts = ((".", "the directory"), ("lib", "its lib/"), ("include", "its include/"))
    for part, which in parts:
        path = os.path.join(tree, part)
        for mode in (0o775, 0o757):
            os.chmod(path, mode)
            err = attempt("library-writable", in_tree, 1, [
                "<stdio.h>", refused % (os.path.join(tree, "bin/.."), which, writable)])
            check("found no C library" not in err, "library-writable", err)
        os.chmod(path, 0o755)
        if os.geteuid() == 0:
            os.chown(path, 65534, 65534)
            attempt("library-owner", in_tree, 1, ["<stdio.h>", refused % (
                os.path.join(tree, "bin/.."), which, "belongs to neither root nor the owner of cc")])
            os.chown(path, 0, 0)
    attempt("library-profile", in_tree)
    # beside the package, as in /deps
    shutil.copytree(library, sibling)
    os.chmod(sibling, 0o755)
    attempt("library-beside", direct)
    os.rename(os.path.join(tree, "lib"), os.path.join(tree, "away"))
    attempt("library-beside", in_tree)
    os.rename(os.path.join(tree, "away"), os.path.join(tree, "lib"))
    beside = os.path.join(root, "../sloplibc")
    for part, which in parts:
        os.chmod(os.path.join(sibling, part), 0o777)
        attempt("library-writable", direct, 1, ["<stdio.h>", refused % (beside, which, writable)])
        attempt("library-writable", in_tree)       # another place has one
        if part == "lib":                          # both are refused: both are named
            os.chmod(os.path.join(tree, part), 0o775)
            attempt("library-writable", in_tree, 1, [
                refused % (os.path.join(tree, "bin/.."), which, writable),
                refused % (beside, which, writable)])
            os.chmod(os.path.join(tree, part), 0o755)
        os.chmod(os.path.join(sibling, part), 0o755)
    shutil.rmtree(sibling)
    # the profile comes before it
    broken(sibling)
    attempt("library-order", in_tree)
    attempt("library-order", direct, 1, ["<stdio.h>"])
    # cc's own package comes first, also when only a part is there: nothing is mixed
    write(root, {"lib/start.o": "broken\n"})
    err = attempt("library-part", in_tree, 1, ["<stdio.h>"])
    check("cc: note" not in err, "library-part", err)
    err = attempt("library-part", in_tree, 1, [os.path.join(root, "lib/")],
                  ("-I", include, "-o", "hello", "hello.c"))
    check(tree not in err and sibling not in err, "library-part", err)
    shutil.rmtree(os.path.join(root, "lib"))
    for name in ("include", "lib"):
        shutil.copytree(os.path.join(library, name), os.path.join(root, name))
    shutil.rmtree(os.path.join(tree, "lib"))
    broken(tree)
    for cc in (direct, in_tree, by_user):
        attempt("library-own", cc)


def build_tree():
    """cc where make puts it: it finds the headers, start.o and the library there."""
    d = os.path.join(WORK, "build-tree")
    write(d, {"hello.c": HELLO})
    rc, out, err = run([os.path.join(TOOLS_DIR, "cc"), "-o", "hello", "hello.c"], d)
    check((rc, out, err) == (0, "", ""), "build-tree", (rc, out, err))
    check(run([os.path.join(d, "hello")], d) == (0, "hello, 42\n", ""), "build-tree", "wrong run")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    for name, cc in (("cc", os.path.join(TOOLS_DIR, "cc")), ("cc-ubsan", CC_UBSAN)):
        t = Tree(name, cc)
        installed = listing(t.root)
        build_cases(t)
        error_cases(t)
        library_cases(t)
        check(listing(t.root) == installed, name, "the installed tree changed")
    if not os.environ.get("SLOPCC_TOOLS"):     # stage 2's tree has no headers beside bin/
        build_tree()
    if failures:
        print("slopcc-cc-test: FAIL (%d of %d checks)" % (len(failures), checks))
        return 1
    shutil.rmtree(WORK)
    print("slopcc-cc-test: PASS (%d checks, cc and cc-ubsan)" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
