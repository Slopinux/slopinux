#!/usr/bin/env python3
"""Differential test of slopcc's semantic analysis against the build compiler with
generated probe programs (make slopcc-sema-diff; docs/slopcc/README.md §6).

A fixed-seed generator writes three kinds of programs:

  expressions  EXPRESSIONS random expressions over variables of every arithmetic and
               pointer type (bit-fields, enums, qualified objects, arrays): operators,
               casts, conditionals, assignments, comma, subscripts, members, sizeof.
               The type slopcc gives each one (--dump-types) is checked with
               _Static_assert(__builtin_types_compatible_p(__typeof__(E), T)); where
               slopcc computes an integer constant value, it is checked too, with
               -Werror=overflow (GCC wraps an overflowing constant, so without it a
               missed overflow would compare equal).
  constants    CONSTANTS random integer constant expressions (constants of every type
               and suffix, character constants, enumerators, sizeof, _Alignof, casts,
               casts of floating constants, every integer operator). Each value slopcc
               computes is checked by GCC; each evaluation slopcc calls undefined
               (overflow, division by zero, shift out of range) must be rejected by
               GCC as well when it is made an error (-Werror with -Woverflow,
               -Wshift-overflow=2, ...), every one, one compile each. A value GCC
               gives a bit-field type of its own (docs/slopcc/README.md §9) is counted, not
               compared.
  layouts      STRUCTS random struct and union definitions (members of every type,
               arrays, nested and anonymous members, bit-fields of every width, unnamed
               and zero-width bit-fields, flexible array members, _Alignas, packed and
               aligned attributes): sizes, alignments, member offsets and bit-field
               positions are checked with oracle.py.

  functions    FUNCTIONS random combinations of the three forms of a function declarator
               (C17 6.7.6.3): prototypes (also with `...`), `()` declarations, old-style
               definitions, prototype and `()` definitions, each pair of one function
               on one line, with a call (any argument count and types) or an
               initialization of a function pointer of another form: the lines slopcc
               rejects must be the lines GCC rejects (compatibility and composite types,
               6.7.6.3p15 and 6.2.7p3; calls with and without a prototype, 6.5.2.2).

Acceptance is compared too: every generated expression is a statement on its own line,
and the lines slopcc rejects must be the lines GCC (-std=c17 -pedantic-errors) rejects.
The first difference is printed and the test fails.
"""

import os
import random
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import oracle  # noqa: E402
import treetypes  # noqa: E402

CC = os.environ.get("CC", "gcc")
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
SLOPCC = os.path.join(BUILD, "bin", "slopcc")
OUT = os.path.join(BUILD, "test", "slopcc", "sema-diff")
SEED = 0x14c
EXPRESSIONS = 3000
CONSTANTS = 3000
STRUCTS = 600
FUNCTIONS = 1500
FN_CHUNK = 4
TIMEOUT = 600
GCC_STRICT = ["-std=c17", "-pedantic-errors"]
GCC_UB = GCC_STRICT + ["-Werror", "-Woverflow", "-Wshift-overflow=2", "-Wshift-negative-value",
                       "-Wshift-count-negative", "-Wshift-count-overflow", "-Wdiv-by-zero"]

# GCC's -pedantic-errors rejects __int128 itself; its copy of every file marks the two
# typedefs __extension__ (on the same line, so line numbers agree).
PRELUDE = """\
typedef __int128 I128; typedef unsigned __int128 U128;
_Bool vb; char vc; signed char vsc; unsigned char vuc; short vs; unsigned short vus;
int vi; unsigned vu; long vl; unsigned long vul; long long vll; unsigned long long vull;
I128 vi128; U128 vu128; float vf; double vd; long double vld;
enum ep { EP0, EP1 = 7 } vep; enum en { EN0 = -3, EN1 } ven;
struct bf { unsigned u3 : 3; unsigned u31 : 31; unsigned u32 : 32; int i5 : 5;
            int i32 : 32; _Bool b1 : 1; } vbf, *pbf;
const int vci = 1; volatile short vvs; const volatile unsigned long vcvul;
int *pi; const int *pci; volatile int *pvi; void *pv; const void *pcv; char *pc;
int ai[4]; long al[3]; int m2[2][3]; struct bf abf[2];
int fi(int); double fd(double, ...);
"""

INT_VARS = ["vb", "vc", "vsc", "vuc", "vs", "vus", "vi", "vu", "vl", "vul", "vll", "vull",
            "vi128", "vu128", "vep", "ven", "vbf.u3", "vbf.u31", "vbf.u32", "vbf.i5",
            "vbf.i32", "vbf.b1", "pbf->u3", "pbf->i5", "vci", "vvs", "vcvul", "ai[1]", "al[2]",
            "m2[1][2]", "abf[1].u31", "*pi", "*pci", "fi(1)", "EP1", "EN0"]
INT_LVALUES = ["vb", "vc", "vsc", "vuc", "vs", "vus", "vi", "vu", "vl", "vul", "vll",
               "vull", "vi128", "vu128", "vep", "vbf.u3", "vbf.i5", "vbf.u32", "ai[0]", "*pi"]
FLOAT_VARS = ["vf", "vd", "vld", "fd(1.0)", "fd(2.0, vf)"]
FLOAT_LVALUES = ["vf", "vd", "vld"]
INT_LITERALS = ["0", "1", "7", "255", "0x7f", "0xff", "0xffff", "0x7fffffff", "0x80000000",
                "0xffffffff", "2147483647", "4294967295", "1u", "1l", "1ul", "1ll", "1ull",
                "0x7fffffffffffffff", "9223372036854775807", "0xffffffffffffffff",
                "18446744073709551615u", "'a'", "'\\377'", "'\\0'", "L'x'", "u'y'", "U'z'",
                "-1", "-2147483647", "100000", "077", "0x10000000000"]
FLOAT_LITERALS = ["1.5", "2.0f", "3.0L", "0x1p3", "1e10", "0.1f", "1e-3L"]
INT_TYPES = ["_Bool", "char", "signed char", "unsigned char", "short", "unsigned short",
             "int", "unsigned", "long", "unsigned long", "long long", "unsigned long long",
             "I128", "U128", "enum ep", "enum en"]
FLOAT_TYPES = ["float", "double", "long double"]
POINTERS = {"pi": "int", "pci": "const int", "pvi": "volatile int", "pc": "char",
            "ai": "int", "&vi": "int", "&vl": "long", "pbf": "struct bf", "abf": "struct bf",
            "m2[1]": "int", "&ai[2]": "int"}


class Gen:
    def __init__(self, rng):
        self.r = rng

    def pick(self, xs):
        return xs[self.r.randrange(len(xs))]

    def integer(self, d):
        r = self.r.randrange(14 if d > 0 else 2)
        if r == 0:
            return self.pick(INT_VARS)
        if r == 1:
            return self.pick(INT_LITERALS)
        if r == 2:
            return "%s%s" % (self.pick(["-", "~", "+", "!"]), self.paren(self.integer(d - 1)))
        if r == 3:
            return "(%s)%s" % (self.pick(INT_TYPES), self.paren(self.arith(d - 1)))
        if r in (4, 5):
            op = self.pick(["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>"])
            return "%s %s %s" % (self.paren(self.integer(d - 1)), op, self.paren(self.integer(d - 1)))
        if r == 6:
            op = self.pick(["<", ">", "<=", ">=", "==", "!=", "&&", "||"])
            return "%s %s %s" % (self.paren(self.arith(d - 1)), op, self.paren(self.arith(d - 1)))
        if r == 7:
            return "%s ? %s : %s" % (self.paren(self.scalar(d - 1)), self.paren(self.integer(d - 1)),
                                     self.paren(self.integer(d - 1)))
        if r == 8:
            return "sizeof %s" % self.paren(self.expr(d - 1))
        if r == 9:
            return "%s %s %s" % (self.pick(INT_LVALUES), self.pick(["=", "+=", "-=", "*=", "|=",
                                                                     "<<=", "^="]),
                                 self.paren(self.integer(d - 1)))
        if r == 10:
            p = self.pick(list(POINTERS))
            q = self.pick([x for x in POINTERS if POINTERS[x] == POINTERS[p] or
                           POINTERS[x].endswith(" " + POINTERS[p]) or
                           POINTERS[p].endswith(" " + POINTERS[x])])
            return "%s - %s" % (self.paren(p), self.paren(q)) if self.r.randrange(2) else \
                "%s %s %s" % (self.paren(p), self.pick(["<", "==", "!="]), self.paren(q))
        if r == 11:
            return "(%s, %s)" % (self.expr(d - 1), self.integer(d - 1))
        if r == 12:
            return "%s%s" % (self.pick(INT_LVALUES[:15]), self.pick(["++", "--"]))
        return "_Alignof(%s)" % self.pick(INT_TYPES + FLOAT_TYPES)

    def floating(self, d):
        r = self.r.randrange(6 if d > 0 else 2)
        if r == 0:
            return self.pick(FLOAT_VARS)
        if r == 1:
            return self.pick(FLOAT_LITERALS)
        if r == 2:
            return "(%s)%s" % (self.pick(FLOAT_TYPES), self.paren(self.arith(d - 1)))
        if r == 3:
            return "%s %s %s" % (self.paren(self.arith(d - 1)), self.pick(["+", "-", "*", "/"]),
                                 self.paren(self.floating(d - 1)))
        if r == 4:
            return "%s %s %s" % (self.pick(FLOAT_LVALUES), self.pick(["=", "+=", "/="]),
                                 self.paren(self.arith(d - 1)))
        return "%s ? %s : %s" % (self.paren(self.scalar(d - 1)), self.paren(self.floating(d - 1)),
                                 self.paren(self.arith(d - 1)))

    def pointer(self, d):
        p = self.pick(list(POINTERS))
        r = self.r.randrange(5 if d > 0 else 1)
        if r == 0:
            return p
        if r == 1:
            return "%s %s %s" % (self.paren(p), self.pick(["+", "-"]), self.paren(self.integer(d - 1)))
        if r == 2:
            q = self.pick([x for x in POINTERS if POINTERS[x] == POINTERS[p]])
            return "%s ? %s : %s" % (self.paren(self.scalar(d - 1)), p, q)
        if r == 3:
            return "%s ? %s : 0" % (self.paren(self.scalar(d - 1)), p)
        return "(%s *)%s" % (self.pick(["int", "const char", "void", "long", "struct bf"]),
                             self.paren(p))

    def arith(self, d):
        return self.floating(d) if self.r.randrange(4) == 0 else self.integer(d)

    def scalar(self, d):
        return self.pointer(d) if self.r.randrange(5) == 0 else self.arith(d)

    def expr(self, d):
        return self.scalar(d)

    @staticmethod
    def paren(e):
        return "(%s)" % e

    # integer constant expressions only
    def constant(self, d):
        r = self.r.randrange(9 if d > 0 else 3)
        if r == 0:
            return self.pick(INT_LITERALS)
        if r == 1:
            return self.pick(["EP1", "EN0", "EN1", "sizeof(long double)", "sizeof(struct bf)",
                              "_Alignof(I128)", "sizeof vi128", "(int)2.5", "(unsigned char)200.7",
                              "(long)1e18", "(_Bool)0.25", "(int)0x1.fp4", "(short)-0x7fff",
                              "(unsigned)4294967295.5", "(long long)9223372036854774784.0"])
        if r == 2:
            return "%s" % self.pick(["0", "1", "2", "31", "32", "63", "64", "127", "128", "-1"])
        if r == 3:
            return "%s%s" % (self.pick(["-", "~", "!", "+"]), self.paren(self.constant(d - 1)))
        if r == 4:
            return "(%s)%s" % (self.pick(INT_TYPES), self.paren(self.constant(d - 1)))
        if r == 7:
            return "%s ? %s : %s" % (self.paren(self.constant(d - 1)), self.paren(self.constant(d - 1)),
                                     self.paren(self.constant(d - 1)))
        op = self.pick(["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", "<", "==", "&&", "||",
                        ">=", "!="])
        return "%s %s %s" % (self.paren(self.constant(d - 1)), op, self.paren(self.constant(d - 1)))


def slopcc(path, mode):
    p = subprocess.run([SLOPCC, mode, path], cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=TIMEOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def gcc(path, flags, mode="-fsyntax-only"):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    text = text.replace("typedef __int128 I128; typedef unsigned __int128 U128;",
                        "__extension__ typedef __int128 I128; "
                        "__extension__ typedef unsigned __int128 U128;", 1)
    p = subprocess.run([CC] + flags + [mode, "-x", "c", "-"], cwd=ROOT, input=text.encode(),
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
    return p.returncode, p.stderr.decode("utf-8", "replace").replace("<stdin>", path)


def error_lines(text, path):
    lines = set()
    pat = re.compile(r"^%s:(\d+):(?:\d+:)? error" % re.escape(path))
    for line in text.splitlines():
        m = pat.match(line)
        if m:
            lines.add(int(m.group(1)))
    return lines


TOP = re.compile(r"^      \S")


BITFIELD = re.compile(r"^member \S+ @\d+\.\d+:\d+: ")


def bitfield_value(lines, start):
    """Whether the expression tree starting at lines[start] (indentation 6) has a value
    that GCC types as a bit-field (its own narrow integer types; C17 6.5.16p3 and
    6.5.17p2 give the declared type): the bit-field itself, an assignment, increment or
    decrement of one, a comma or conditional with one as an operand."""
    nodes = []
    i = start
    while i < len(lines) and lines[i].startswith("      "):
        text = lines[i].lstrip(" ")
        nodes.append(((len(lines[i]) - len(text)) // 2, text))
        i += 1
    for k, (depth, text) in enumerate(nodes):
        kids = []
        for depth2, text2 in nodes[k + 1:]:
            if depth2 <= depth:
                break
            if depth2 == depth + 1:
                kids.append(text2)
        if k == 0 and BITFIELD.match(text):
            return True
        if re.match(r"^(assign|postinc|postdec|preinc|predec|comma|cond)", text) and \
                any(BITFIELD.match(c) for c in kids):
            return True
    return False


def expression_types(dump):
    """line -> (type text, value or None or 'undefined', bit-field value) of each
    expression statement."""
    out = {}
    lines = dump.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r"^    expr (\d+)$", line)
        if not m or i + 1 >= len(lines):
            continue
        top = lines[i + 1]
        rest = top.split(": ", 1)[1]
        value = None
        m2 = re.search(r" = (-?\d+|<undefined>)( \(comma: [^()]*\))?$", rest)
        if m2:
            # a comma operator's value is no constant expression (6.6p3): type only
            value = m2.group(1) if m2.group(2) is None else None
            rest = rest[:m2.start()]
        else:
            # an arithmetic constant expression, also one with an error where evaluated
            m3 = re.search(r" constant( <undefined>| <maybe undefined>| \(comma: [^()]*\))?$",
                           rest)
            if m3:
                rest = rest[:m3.start()]
        if rest.endswith(" lvalue"):
            rest = rest[:-len(" lvalue")]
        out[int(m.group(1))] = (rest, value, bitfield_value(lines, i + 1))
    return out


def u128(value):
    v = int(value) % (1 << 128)
    return "(((U128)0x%xULL << 64) | 0x%xULL)" % (v >> 64, v & ((1 << 64) - 1))


def expression_batch(name, exprs, failures, stats):
    """Writes the expressions as statements, compares acceptance, types and values."""
    path = os.path.join(OUT, name + ".c")
    head = PRELUDE + "void probes(void)\n{\n"
    first = head.count("\n") + 1
    with open(path, "w", encoding="utf-8") as f:
        f.write(head + "".join("    %s;\n" % e for e in exprs) + "}\n")
    rc, dump, err = slopcc(path, "--dump-types")
    grc, gerr = gcc(path, GCC_STRICT)
    s_bad = error_lines(err, path)
    g_bad = error_lines(gerr, path)
    if rc not in (0, 1) or (rc == 1 and not s_bad):
        failures.append("%s: slopcc status %d\n%s" % (name, rc, err[:2000]))
        return
    if s_bad != g_bad:
        diff = sorted(s_bad ^ g_bad)[0]
        failures.append("%s line %d: %s rejects it but %s accepts it: %s\n%s" % (
            name, diff, "slopcc" if diff in s_bad else CC, CC if diff in s_bad else "slopcc",
            exprs[diff - first] if 0 <= diff - first < len(exprs) else "?",
            "\n".join(l for l in (err + gerr).splitlines() if ":%d:" % diff in l)[:2000]))
        return
    stats["rejected"] += len(s_bad)
    if rc != 0:
        # analyse the accepted ones alone to get their types
        exprs = [e for i, e in enumerate(exprs) if first + i not in s_bad]
        if not exprs:
            return
        with open(path, "w", encoding="utf-8") as f:
            f.write(head + "".join("    %s;\n" % e for e in exprs) + "}\n")
        rc, dump, err = slopcc(path, "--dump-types")
        if rc != 0:
            failures.append("%s: slopcc rejects the accepted expressions:\n%s" % (name, err[:2000]))
            return
    types = expression_types(dump)
    asserts, undefined = [], []
    for i, e in enumerate(exprs):
        line = first + i
        if line not in types:
            failures.append("%s line %d: no analysed expression in the dump" % (name, line))
            return
        ty, value, bitfield = types[line]
        if bitfield:
            stats["bitfield"] += 1
            continue
        try:
            ctype = treetypes.c_type(ty)
        except (treetypes.Unsupported, ValueError):
            stats["inexpressible"] += 1
            continue
        asserts.append("_Static_assert(__builtin_types_compatible_p(__typeof__(%s), %s), "
                       "\"line %d type\");" % (e, ctype, line))
        stats["types"] += 1
        if value == "<undefined>":
            undefined.append((line, e))
        elif value is not None:
            asserts.append("_Static_assert((U128)(%s) == %s, \"line %d value %s\");"
                           % (e, u128(value), line, value))
            stats["values"] += 1
    check = os.path.join(OUT, name + "-check.c")
    with open(check, "w", encoding="utf-8") as f:
        f.write(PRELUDE + "\n".join(asserts) + "\n")
    # overflow warnings are errors: a value slopcc computes as defined must not overflow
    grc, gerr = gcc(check, ["-std=c17", "-Woverflow", "-Werror=overflow"])
    if grc != 0:
        failures.append("%s: %s disagrees with slopcc's types or values:\n%s" % (name, CC, gerr[:3000]))
    for line, e in undefined:
        ub = os.path.join(OUT, name + "-undefined.c")
        with open(ub, "w", encoding="utf-8") as f:
            f.write(PRELUDE + "_Static_assert((%s) || 1, \"undefined\");\n" % e)
        grc, gerr = gcc(ub, GCC_UB)
        stats["undefined"] += 1
        if grc == 0:
            failures.append("%s line %d: slopcc finds the evaluation undefined, %s accepts it with "
                            "%s: %s" % (name, line, CC, " ".join(GCC_UB), e))


class Layout:
    def __init__(self, rng):
        self.r = rng
        self.defined = []   # names of complete struct/union types usable as members
        self.n = 0
        self.names = 0

    def name(self):
        self.names += 1
        return "m%d" % self.names

    def pick(self, xs):
        return xs[self.r.randrange(len(xs))]

    def member_type(self):
        # an earlier struct or union now and then (never in an array, so sizes stay small)
        if self.defined and self.r.randrange(8) == 0:
            return self.pick(self.defined[-6:])
        return self.pick(["char", "short", "int", "long", "long long", "float", "double",
                          "long double", "I128", "unsigned char", "void *", "_Bool",
                          "unsigned short"])

    def bitfield(self):
        t = self.pick(["int", "unsigned", "signed int", "_Bool", "unsigned int"])
        maxw = 1 if t == "_Bool" else 32
        w = self.r.randrange(maxw + 1)
        if w == 0 or self.r.randrange(6) == 0:
            return "%s : %d;" % (t, w)
        return "%s %s : %d;" % (t, self.name(), w)

    def body(self, depth, allow_flex):
        members = []
        count = 1 + self.r.randrange(6)
        for i in range(count):
            r = self.r.randrange(10)
            name = self.name()
            if r < 3:
                members.append(self.bitfield())
            elif r == 3 and depth < 2:
                members.append("%s { %s };" % (self.pick(["struct", "union"]),
                                               self.body(depth + 1, False)))
            else:
                t = self.member_type()
                decl = "%s %s" % (t, name)
                if t not in self.defined and self.r.randrange(4) == 0:
                    decl += "[%d]" % (1 + self.r.randrange(4))
                q = self.r.randrange(12)
                if q == 0 and t not in self.defined:
                    decl = "_Alignas(%d) %s" % (self.pick([16, 32, 64]), decl)
                elif q == 1:
                    decl += " __attribute__((packed))"
                elif q == 2:
                    decl += " __attribute__((aligned(%d)))" % self.pick([1, 2, 4, 8, 16, 32])
                members.append(decl + ";")
        if not any(" m" in m for m in members):
            members.append("int %s;" % self.name())
        if allow_flex and self.r.randrange(8) == 0:
            members.append("%s flex[];" % self.pick(["char", "int", "double", "long double"]))
        return "\n    ".join(members)  # a line each: anonymous members are told apart

    def definition(self):
        kind = self.pick(["struct", "struct", "union"])
        name = "s%d" % self.n
        self.n += 1
        attr = ""
        q = self.r.randrange(10)
        if q == 0:
            attr = " __attribute__((packed))"
        elif q == 1:
            attr = " __attribute__((aligned(%d)))" % self.pick([2, 8, 16, 64])
        text = "%s %s { %s }%s;" % (kind, name, self.body(0, kind == "struct"), attr)
        if "flex[]" not in text:
            self.defined.append("%s %s" % (kind, name))
        return text


def layouts(rng, failures, stats):
    gen = Layout(rng)
    defs = [gen.definition() for _ in range(STRUCTS)]
    path = os.path.join(OUT, "layouts.c")
    with open(path, "w", encoding="utf-8") as f:
        f.write(PRELUDE.splitlines()[0] + "\n" + "\n".join(defs) + "\n")
    rc, dump, err = slopcc(path, "--dump-types")
    grc, gerr = gcc(path, GCC_STRICT)
    if (rc == 0) != (grc == 0):
        failures.append("layouts: slopcc status %d, %s status %d:\n%s\n%s" %
                        (rc, CC, grc, err[:2000], gerr[:2000]))
        return
    if rc != 0:
        failures.append("layouts: the generator wrote an invalid program:\n%s" % err[:2000])
        return
    text, bitprobes, checks, skipped = oracle.probes(dump, set(), "__slopprobe")
    with open(path, "rb") as f:
        source = f.read()
    problems = oracle.gcc_check(CC, source, text, bitprobes, ["-std=c17"], ROOT, TIMEOUT)
    stats["layout_checks"] += checks
    stats["layout_skipped"] += len(skipped)
    for p in problems:
        failures.append("layouts: %s disagrees:\n%s" % (CC, p))


FN_PARAMS = ["char", "signed char", "unsigned char", "short", "unsigned short", "int",
             "unsigned", "long", "unsigned long", "float", "double", "long double", "_Bool",
             "enum fe1", "enum fe2", "char *", "const int *", "void *", "struct fs *"]
FN_ARGS = ["(char)1", "(short)2", "3", "4u", "5L", "(float)1", "2.0", "3.0L", "(_Bool)1",
           "fa1", "fa2", "(char *)0", "0", "(void *)0", "(const int *)0"]
FN_PRELUDE = "enum fe1 { fa1 }; enum fe2 { fa2 = -1 }; struct fs;\n"


class Functions:
    """One line per case: two declarations of one function, then a call or a pointer."""

    def __init__(self, rng):
        self.rng = rng

    def params(self):
        return [self.rng.choice(FN_PARAMS) for _ in range(self.rng.randrange(4))]

    @staticmethod
    def decl(name, form, params, variadic):
        names = ["p%d" % i for i in range(len(params))]
        if form == "proto":
            ps = ", ".join(params) + (", ..." if variadic and params else "")
            return "int %s(%s);" % (name, ps or "void")
        if form == "empty":
            return "int %s();" % name
        if form == "olddef":
            decls = " ".join("%s %s;" % (t, n) for t, n in zip(params, names))
            return "int %s(%s) %s { return 0; }" % (name, ", ".join(names), decls)
        if form == "protodef":
            ps = ", ".join("%s %s" % (t, n) for t, n in zip(params, names))
            ps += ", ..." if variadic and ps else ""
            return "int %s(%s) { return 0; }" % (name, ps or "void")
        return "int %s() { return 0; }" % name  # emptydef

    def case(self, i):
        rng = self.rng
        name = "fn%d" % i
        forms = ["proto", "empty", "olddef", "protodef", "emptydef"]
        a = rng.choice(forms)
        b = rng.choice([f for f in forms if not (a.endswith("def") and f.endswith("def"))])
        shared = self.params()
        parts = []
        variadic = []
        for form in (a, b):
            params = shared if rng.random() < 0.6 else self.params()
            v = rng.random() < 0.2
            variadic.append(v and bool(params) and form in ("proto", "protodef"))
            parts.append(self.decl(name, form, params, v))
        r = rng.random()
        pointer = None
        if r < 0.5:
            args = ", ".join(rng.choice(FN_ARGS) for _ in range(rng.randrange(4)))
            parts.append("void fc%d(void) { (void)%s(%s); }" % (i, name, args))
        elif r < 0.8:
            params = self.params()
            form = rng.choice(["(%s)" % (", ".join(params) or "void"), "()"])
            pointer = "proto" if form != "()" else "empty"
            parts.append("int (*fp%d)%s = %s;" % (i, form, name))
        return " ".join(parts), dict(forms=(a, b), variadic=variadic, pointer=pointer)


# Where slopcc differs from GCC by the owner's answers of 2026-12-07 (D-113): a case of
# a line slopcc and GCC judge differently -> the named class, or None (a failure).
FN_OWNER_CLASSES = {
    "proto-vs-definition": "a prototype pointer to a function defined without one, "
                           "checked by the definition's parameters (6.7.6.3p15; GCC: `()`)",
    "variadic-after-definition": "a `...` prototype after an old-style definition, "
                                 "accepted (6.7.6.3p15; GCC refuses it after)",
}


def fn_owner_class(meta, slopcc_rejects, errors):
    a, b = meta["forms"]
    defined = a in ("olddef", "emptydef") or b in ("olddef", "emptydef")
    if slopcc_rejects and defined and meta["pointer"] == "proto" and errors and \
            all("error: incompatible pointer types initializing" in e for e in errors):
        return "proto-vs-definition"
    if not slopcc_rejects and a == "olddef" and b == "proto" and meta["variadic"][1]:
        return "variadic-after-definition"
    return None


def functions(rng, failures, stats):
    gen = Functions(rng)
    made = [gen.case(i) for i in range(FUNCTIONS)]
    cases = [c for c, _ in made]
    metas = [m for _, m in made]
    first = FN_PRELUDE.count("\n") + 1
    path = os.path.join(OUT, "functions.c")
    with open(path, "w", encoding="utf-8") as f:
        f.write(FN_PRELUDE + "\n".join(cases) + "\n")
    grc, gerr = gcc(path, GCC_STRICT)
    g_bad = error_lines(gerr, path)
    # slopcc stops after 20 errors (PP_MAX_ERRORS): FN_CHUNK cases per run
    s_bad, s_err = set(), {}
    chunk_path = os.path.join(OUT, "functions-chunk.c")
    for start in range(0, FUNCTIONS, FN_CHUNK):
        with open(chunk_path, "w", encoding="utf-8") as f:
            f.write(FN_PRELUDE + "\n".join(cases[start:start + FN_CHUNK]) + "\n")
        rc, _, err = slopcc(chunk_path, "-fsyntax-only")
        bad = error_lines(err, chunk_path)
        if rc not in (0, 1) or (rc == 1) != bool(bad) or "too many errors" in err:
            failures.append("functions: slopcc status %d on cases %d-%d:\n%s" %
                            (rc, start, start + FN_CHUNK - 1, err[:2000]))
        for n in bad:
            line = n + start
            s_bad.add(line)
            s_err[line] = "\n".join(l for l in err.splitlines() if ":%d: " % n in l)
    owner = {k: 0 for k in FN_OWNER_CLASSES}
    for n in sorted(s_bad ^ g_bad):
        mine = n in s_bad
        cls = fn_owner_class(metas[n - first], mine, s_err.get(n, "").splitlines()) \
            if n >= first else None
        if cls is not None:
            owner[cls] += 1
            continue
        failures.append("functions: line %d is rejected by %s only: %s\n%s" %
                        (n, "slopcc" if mine else CC,
                         cases[n - first] if n >= first else "(prelude)",
                         s_err[n] if mine else "\n".join(
                             l for l in gerr.splitlines() if ".c:%d:" % n in l)[:1500]))
    stats["fn_rejected"] = len(s_bad & g_bad)
    stats["fn_accepted"] = FUNCTIONS - len(s_bad | g_bad)
    stats["fn_owner"] = owner


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-sema-diff: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    os.makedirs(OUT, exist_ok=True)
    rng = random.Random(SEED)
    gen = Gen(rng)
    failures = []
    stats = dict(types=0, values=0, undefined=0, rejected=0,
                 inexpressible=0, bitfield=0, layout_checks=0, layout_skipped=0)
    batch = 500
    exprs = [gen.expr(1 + rng.randrange(4)) for _ in range(EXPRESSIONS)]
    for i in range(0, len(exprs), batch):
        expression_batch("expr%02d" % (i // batch), exprs[i:i + batch], failures, stats)
    consts = [gen.constant(1 + rng.randrange(5)) for _ in range(CONSTANTS)]
    for i in range(0, len(consts), batch):
        expression_batch("const%02d" % (i // batch), consts[i:i + batch], failures, stats)
    layouts(rng, failures, stats)
    functions(rng, failures, stats)
    for f in failures[:20]:
        print("slopcc-sema-diff: FAIL: " + f)
    if failures:
        print("slopcc-sema-diff: FAIL (%d problems)" % len(failures))
        return 1
    print("slopcc-sema-diff: PASS (%d generated expressions and %d constant expressions: %d "
          "types and %d values equal to %s's, all %d undefined evaluations also rejected by %s, "
          "%d rejected by both, %d types not expressible, %d bit-field values not compared "
          "(GCC's own bit-field types); %d structs and unions: %d layout items equal, %d "
          "not compared (no file-scope name reaches them); %d function-form cases: %d "
          "accepted and %d rejected by both, %s)" %
          (EXPRESSIONS, CONSTANTS, stats["types"], stats["values"], CC, stats["undefined"], CC,
           stats["rejected"], stats["inexpressible"],
           stats["bitfield"], STRUCTS, stats["layout_checks"], stats["layout_skipped"],
           FUNCTIONS, stats["fn_accepted"], stats["fn_rejected"],
           ", ".join("%d differ by the owner's decision: %s" % (v, FN_OWNER_CLASSES[k])
                     for k, v in sorted(stats["fn_owner"].items()))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
