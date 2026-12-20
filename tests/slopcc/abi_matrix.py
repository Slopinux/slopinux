#!/usr/bin/env python3
"""slopcc ABI matrix (make slopcc-abi-matrix; docs/slopcc/README.md §14, sub-item 14f).

Generates calls between two translation units, A and B, that cover every argument
class of the System V x86-64 ABI (3.2.3) by value and through `...` (3.5.7), and
every return class:

  the types: every scalar type (_Bool, the character, short, int, long and long long
      types signed and unsigned, a pointer, float, double, long double, __int128 signed
      and unsigned) and a catalogue of structures and unions chosen to reach each
      classification rule: INTEGER, SSE, both in either order, two SSE eightbytes,
      a float pair sharing an eightbyte with an int, X87 (long double members, always
      memory as arguments, %st0 as a result), MEMORY by size, by an unaligned
      (packed) member and by X87UP without X87, __int128 members, arrays, nested
      structures, bit-fields, unions merging classes (among them INTEGER with X87 and
      X87UP, which gives INTEGER), over-aligned structures, packed structures inside
      structures, unions, arrays and each other, some of them random (nested());
  the signatures, for each type T: `T f(T)`; T after five integer arguments (one
      general register left: a two-register T goes to the stack) and after six;
      T after seven doubles and after eight; T as the only variadic argument, after
      five longs, after seven doubles; then a fixed set of random signatures of 1 to
      16 arguments of any types, and random variadic calls; every fourth call goes
      through a function pointer;
  the directions: each signature twice, once called from A and defined in B and once
      the other way round.

Each callee compares every argument it receives (every named member of a structure;
of a union, the member listed in UNION_CHECK, which covers every byte but a long
double's padding) with the value the caller passed and each caller compares the result; a mismatch prints the test,
the argument and the direction. The pair is linked four times like the project's
programs (sloplibc's start.o and libsloplibc.a): A by slopcc and B by GCC, A by GCC
and B by slopcc (so slopcc code calls and is called by GCC code, both ways, in both
link orders), both by GCC (the generated program itself is right) and both by slopcc;
every build must run every test with no mismatch. slopcc-ubsan must give the same
assembly as slopcc.

The generator is deterministic (a fixed seed). Run with N (default 1) to generate N
independent random parts after the systematic ones.
"""

import os
import random
import shlex
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import childrun  # noqa: E402
import limits  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
CC = os.environ.get("CC", "gcc")
CFLAGS = [f for f in shlex.split(os.environ.get("CFLAGS", "")) if f not in ("-MMD", "-MP")]
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
WORK = os.path.join(BUILD, "test", "slopcc", "abi-matrix")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64"]
TIMEOUT = limits.limit("slopcc-abi-matrix")

# ------------------------------------------------------------------ the types

# scalar name -> (C spelling, kind, bits)
SCALARS = {
    "B": ("_Bool", "bool", 1),
    "c": ("char", "int", -8),
    "sc": ("signed char", "int", -8),
    "uc": ("unsigned char", "int", 8),
    "s": ("short", "int", -16),
    "us": ("unsigned short", "int", 16),
    "i": ("int", "int", -32),
    "u": ("unsigned", "int", 32),
    "l": ("long", "int", -64),
    "ul": ("unsigned long", "int", 64),
    "ll": ("long long", "int", -64),
    "ull": ("unsigned long long", "int", 64),
    "p": ("char *", "ptr", 64),
    "f": ("float", "float", 24),
    "d": ("double", "float", 53),
    "L": ("long double", "float", 64),
    "q": ("__int128", "int", -128),
    "uq": ("unsigned __int128", "int", 128),
}

# structures and unions: name -> (keyword, [(scalar, member, count or None, bits or
# None)], attribute text)
PACKED = "__attribute__((packed))"
AGGS = {
    "S1c": ("struct", [("c", "a", None, None)], ""),
    "S2s": ("struct", [("s", "a", None, None)], ""),
    "S3c": ("struct", [("uc", "a", 3, None)], ""),
    "S4i": ("struct", [("i", "a", None, None)], ""),
    "S5c": ("struct", [("sc", "a", 5, None)], ""),
    "S6s": ("struct", [("us", "a", 3, None)], ""),
    "S7c": ("struct", [("uc", "a", 7, None)], ""),
    "S8l": ("struct", [("l", "a", None, None)], ""),
    "S8ii": ("struct", [("i", "a", None, None), ("i", "b", None, None)], ""),
    "S9c": ("struct", [("uc", "a", 9, None)], ""),
    "S12i": ("struct", [("i", "a", 3, None)], ""),
    "S16ll": ("struct", [("l", "a", None, None), ("ul", "b", None, None)], ""),
    "S16icl": ("struct", [("i", "a", None, None), ("c", "b", None, None),
                          ("l", "c", None, None)], ""),
    "S16p": ("struct", [("p", "a", None, None), ("s", "b", None, None)], ""),
    "S17c": ("struct", [("uc", "a", 17, None)], ""),
    "S24l": ("struct", [("l", "a", 3, None)], ""),
    "Sf": ("struct", [("f", "a", None, None)], ""),
    "Sff": ("struct", [("f", "a", None, None), ("f", "b", None, None)], ""),
    "Sfff": ("struct", [("f", "a", 3, None)], ""),
    "Sffff": ("struct", [("f", "a", 4, None)], ""),
    "Sd": ("struct", [("d", "a", None, None)], ""),
    "Sdd": ("struct", [("d", "a", None, None), ("d", "b", None, None)], ""),
    "Sddd": ("struct", [("d", "a", 3, None)], ""),
    "Sfi": ("struct", [("f", "a", None, None), ("i", "b", None, None)], ""),
    "Sif": ("struct", [("i", "a", None, None), ("f", "b", None, None)], ""),
    "Sdi": ("struct", [("d", "a", None, None), ("i", "b", None, None)], ""),
    "Sid": ("struct", [("i", "a", None, None), ("d", "b", None, None)], ""),
    "Sld": ("struct", [("l", "a", None, None), ("d", "b", None, None)], ""),
    "Sdl": ("struct", [("d", "a", None, None), ("ul", "b", None, None)], ""),
    "Sfd": ("struct", [("f", "a", None, None), ("d", "b", None, None)], ""),
    "Sdf": ("struct", [("d", "a", None, None), ("f", "b", None, None)], ""),
    "Sffi": ("struct", [("f", "a", None, None), ("f", "b", None, None),
                        ("i", "c", None, None)], ""),
    "Sffif": ("struct", [("f", "a", None, None), ("f", "b", None, None),
                         ("i", "c", None, None), ("f", "d", None, None)], ""),
    "Scd": ("struct", [("c", "a", None, None), ("d", "b", None, None)], ""),
    "Spf": ("struct", [("p", "a", None, None), ("f", "b", None, None)], ""),
    "SL": ("struct", [("L", "a", None, None)], ""),
    "SLi": ("struct", [("L", "a", None, None), ("i", "b", None, None)], ""),
    "SiL": ("struct", [("i", "a", None, None), ("L", "b", None, None)], ""),
    "Sq": ("struct", [("q", "a", None, None)], ""),
    "Suqc": ("struct", [("c", "a", None, None), ("uq", "b", None, None)], ""),
    "SA16": ("struct", [("l", "a", None, None)], "__attribute__((aligned(16)))"),
    "SA16d": ("struct", [("d", "a", None, None)], "__attribute__((aligned(16)))"),
    "Snest": ("struct", [("Sff", "p", None, None), ("i", "k", None, None)], ""),
    "Snest2": ("struct", [("S1c", "a", 3, None), ("s", "b", None, None)], ""),
    "Snest3": ("struct", [("Sd", "a", None, None), ("Sf", "b", 2, None)], ""),
    "Sbf": ("struct", [("u", "a", None, 3), ("u", "b", None, 13), ("i", "c", None, 16)], ""),
    "Sbf2": ("struct", [("u", "a", None, 30), ("u", "b", None, 30), ("i", "c", None, 30)], ""),
    "Sbf3": ("struct", [("c", "a", None, None), ("i", "b", None, 4), ("f", "c", None, None)],
             ""),
    "Sbf4": ("struct", [("u", "a", None, 1), ("d", "b", None, None)], ""),
    "Spk5": ("struct", [("c", "a", None, None), ("i", "b", None, None)],
             "__attribute__((packed))"),
    "Spk9": ("struct", [("c", "a", None, None), ("l", "b", None, None)],
             "__attribute__((packed))"),
    "Spk8": ("struct", [("i", "a", None, None), ("i", "b", None, None)],
             "__attribute__((packed))"),
    "Spkd": ("struct", [("i", "a", None, None), ("d", "b", None, None)],
             "__attribute__((packed))"),
    "Uif": ("union", [("i", "a", None, None), ("f", "b", None, None)], ""),
    "Ufd": ("union", [("f", "a", None, None), ("d", "b", None, None)], ""),
    "Uld": ("union", [("d", "a", None, None), ("l", "b", None, None)], ""),
    "Uc12": ("union", [("uc", "a", 12, None), ("i", "b", None, None)], ""),
    "UL": ("union", [("L", "a", None, None), ("l", "b", None, None)], ""),
    "Udd": ("union", [("Sdd", "a", None, None), ("d", "b", None, None)], ""),
    "Ufi": ("union", [("Sff", "a", None, None), ("l", "b", None, None)], ""),
    # INTEGER merged with X87 and X87UP gives INTEGER (3.2.3 rule (4)(c) before (4)(d)):
    # two INTEGER eightbytes, in registers
    "ULc16": ("union", [("L", "a", None, None), ("uc", "b", 16, None)], ""),
    "ULl2": ("union", [("L", "a", None, None), ("l", "b", 2, None)], ""),
    # and their neighbours: X87 with SSE (MEMORY), X87 with a 4-byte INTEGER (the
    # second eightbyte X87UP alone: MEMORY)
    "ULd": ("union", [("L", "a", None, None), ("d", "b", None, None)], ""),
    "ULi": ("union", [("L", "a", None, None), ("i", "b", None, None)], ""),
    # packed structures inside others: what counts is a scalar's offset in the whole
    # argument, not in the structure that declares it (D-144 choice 12). The P* are the
    # inner ones; the N* say where the scalar lands.
    "Pi": ("struct", [("i", "x", None, None)], PACKED),
    "Pci": ("struct", [("c", "b", None, None), ("i", "x", None, None)], PACKED),
    "Pd": ("struct", [("d", "x", None, None)], PACKED),
    "PL": ("struct", [("L", "x", None, None)], PACKED),
    "Pq": ("struct", [("q", "x", None, None)], PACKED),
    "Psi": ("struct", [("s", "a", None, None), ("Pi", "b", None, None)], PACKED),
    "Pc2ci": ("struct", [("c", "a", 2, None), ("Pci", "b", None, None)], PACKED),
    "Paic": ("struct", [("i", "x", None, None), ("c", "b", None, None)], PACKED),
    "PUi": ("union", [("Pi", "a", None, None), ("uc", "b", 4, None)], ""),
    "PUci": ("union", [("Pci", "a", None, None), ("uc", "b", 5, None)], ""),
    "PUbf": ("union", [("u", "a", None, 22)], PACKED),
    "PUb1": ("union", [("u", "a", None, 1)], PACKED),
    "PUb12": ("union", [("u", "a", None, 12)], PACKED),
    "Pb16": ("struct", [("u", "a", None, 16)], PACKED),
    "Sb8": ("struct", [("i", "a", None, 8)], ""),
    "PA4": ("struct", [("c", "a", None, None)], "__attribute__((aligned(4)))"),
    "Sbf4c": ("struct", [("u", "a", None, 3), ("u", "b", None, 13)], ""),
    "Pal": ("struct", [("c", "a", None, None), ("c", "b", None, None)], ""),
    "Nci": ("struct", [("c", "c", None, None), ("Pi", "i", None, None)], ""),    # at 1
    "Nc3ci": ("struct", [("c", "c", 3, None), ("Pci", "i", None, None)], ""),    # at 4
    "Ncd": ("struct", [("c", "c", None, None), ("Pd", "d", None, None)], ""),    # at 1
    "Nid": ("struct", [("i", "c", None, None), ("Pd", "d", None, None)], ""),    # at 4
    "Nld": ("struct", [("l", "c", None, None), ("Pd", "d", None, None)], ""),    # at 8
    "NL": ("struct", [("PL", "a", None, None)], ""),
    "Nq": ("struct", [("Pq", "a", None, None)], ""),
    "Nbfi": ("struct", [("u", "a", None, 5), ("Pi", "b", None, None)], ""),      # at 1
    # three deep: at 3, and at 4 (3 in the middle structure)
    "Ncsi": ("struct", [("c", "c", None, None), ("Psi", "i", None, None)], ""),
    "Ncsci": ("struct", [("c", "c", None, None), ("Pc2ci", "i", None, None)], ""),
    # arrays: each element at its own offset, but GCC checks only the first
    "Ncai": ("struct", [("c", "c", None, None), ("Pi", "a", 2, None)], ""),      # at 1
    "Nc3aci": ("struct", [("c", "c", 3, None), ("Pci", "a", 2, None)], ""),      # at 4, 9
    "Nasi": ("struct", [("Psi", "a", 2, None)], ""),                             # at 2, 8
    "Naic": ("struct", [("Paic", "a", 3, None)], ""),                            # at 0, 5, 10
    # unions with packed members, and a bit-field of a union (checked by its type)
    "NcU": ("struct", [("c", "c", None, None), ("PUi", "u", None, None)], ""),   # at 1
    "Nc3U": ("struct", [("c", "c", 3, None), ("PUci", "u", None, None)], ""),    # at 4
    "Nc3Ubf": ("struct", [("c", "c", 3, None), ("PUbf", "u", None, None)], ""),  # at 3
    "Ncub1": ("struct", [("c", "c", None, None), ("PUb1", "u", None, None)], ""),
    "Nsub12": ("struct", [("s", "c", None, None), ("PUb12", "u", None, None)], ""),
    "Ud0": ("union", [("d", "a", None, None), ("u", "", None, 0)], ""),          # INTEGER
    "UNci": ("union", [("Nci", "a", None, None), ("uc", "b", 5, None)], ""),     # at 1
    # a packed outer structure: its inner structure may be misaligned for its type while
    # every scalar is aligned (characters, bit-fields)
    "PcS4i": ("struct", [("c", "c", None, None), ("S4i", "i", None, None)], PACKED),
    "PsA4": ("struct", [("s", "c", None, None), ("PA4", "a", None, None)], PACKED),
    "Pcal": ("struct", [("c", "c", None, None), ("Pal", "a", None, None)], PACKED),
    # but a bit-field of 16 bits in the place of a short counts as one (Sbf's c, here
    # at 3), unless it is packed itself
    "Pcbf": ("struct", [("c", "c", None, None), ("Sbf", "b", None, None)], PACKED),
    "Pcbf4": ("struct", [("c", "c", None, None), ("Sbf4c", "b", None, None)], PACKED),
    "Ncb16": ("struct", [("c", "c", None, None), ("Pb16", "b", None, None)], ""),
    # the second element's last byte, padding, gives the second eightbyte the element's class
    "Ncab8": ("struct", [("c", "c", None, None), ("Sb8", "a", 2, None)],
              "__attribute__((packed, aligned(8)))"),
    # ULi is MEMORY by itself (X87UP without X87), so also inside another union
    "NULi": ("union", [("ULi", "a", None, None), ("uc", "b", 16, None)], ""),
}
NESTED = 24  # random nests, added by nested()

# the member of a union that is set and checked: one that covers every byte of the
# union except a long double's padding (the first member when not listed)
UNION_CHECK = {"Ufd": "b", "Uc12": "a", "ULc16": "b", "ULl2": "b", "NULi": "b"}

# members declared with _Alignas
ALIGNAS = {("Pal", "a"): 4}


def nested(rng, n):
    """n random structures of at most 16 bytes of packed members, each two to four deep;
    the types they are made of are in the catalogue too."""
    small = {"c": 1, "uc": 1, "s": 2, "i": 4, "u": 4, "f": 4, "l": 8, "d": 8, "p": 8}
    made = 0
    while made < n:
        chain, inner, used = {}, None, 0
        for depth in range(rng.randrange(2, 5)):
            members = []
            for m in "abc"[:rng.randrange(1, 4)]:
                t = rng.choice(list(small))
                count = rng.choice([None, None, None, 2, 3]) if small[t] < 4 else None
                members.append((t, m, count, None))
                used += small[t] * (count or 1)
            if inner:
                members.insert(rng.randrange(len(members) + 1), (inner, "n", None, None))
            inner = "R%d_%d" % (made, depth)
            chain[inner] = ("struct", members, rng.choice([PACKED, PACKED, ""]))
        if used <= 16:
            AGGS.update(chain)
            made += 1


nested(random.Random(2112), NESTED)

# the variadic argument types: those default argument promotions leave alone
VARIADIC = ["i", "u", "l", "ul", "ll", "ull", "p", "d", "L", "q", "uq"] + list(AGGS)


def cname(t):
    if t in SCALARS:
        return SCALARS[t][0]
    return "%s %s" % (AGGS[t][0], t)


def definitions():
    out = []
    for name, (kw, members, attr) in AGGS.items():
        body = []
        for t, m, count, bits in members:
            decl = "    %s %s" % (cname(t), m)
            if (name, m) in ALIGNAS:
                decl = "    _Alignas(%d) %s %s" % (ALIGNAS[name, m], cname(t), m)
            if count:
                decl += "[%d]" % count
            if bits is not None:
                decl += " : %d" % bits
            body.append(decl + ";")
        out.append("%s %s {\n%s\n} %s;" % (kw, name, "\n".join(body), attr))
    return "\n".join(out)


# ----------------------------------------------------------------- the values

def scalar_value(rng, t, bits=None):
    """(C expression, cast type) for a random value of scalar type t."""
    spell, kind, width = SCALARS[t]
    if kind == "bool":
        return str(rng.randrange(2))
    if kind == "ptr":
        return "(pool + %d)" % rng.randrange(64)
    if kind == "float":
        if t == "f":
            m, e = rng.randrange(-(1 << 24) + 1, 1 << 24), rng.randrange(-40, 40)
            return "%s%sf" % ("-" if m < 0 else "", hexfloat(abs(m), e))
        if t == "d":
            m, e = rng.randrange(-(1 << 53) + 1, 1 << 53), rng.randrange(-300, 300)
            return "%s%s" % ("-" if m < 0 else "", hexfloat(abs(m), e))
        m, e = rng.randrange(-(1 << 64) + 1, 1 << 64), rng.randrange(-4000, 4000)
        return "%s%sL" % ("-" if m < 0 else "", hexfloat(abs(m), e))
    if bits is not None:
        width = -bits if width < 0 else bits
    signed = width < 0
    n = abs(width)
    v = rng.randrange(-(1 << (n - 1)) + 1, 1 << (n - 1)) if signed else rng.randrange(1 << n)
    if n <= 64:
        if t in ("l", "ll", "ul", "ull") or n > 32:
            return "(%s)%s0x%xull" % (spell, "-" if v < 0 else "", abs(v))
        return "(%s)%d" % (spell, v)
    u = v % (1 << 128)
    return "(%s)(((unsigned __int128)0x%xull << 64) | 0x%xull)" % (spell, u >> 64,
                                                                  u & ((1 << 64) - 1))


def hexfloat(m, e):
    if m == 0:
        return "0x0p0"
    return "0x%xp%d" % (m, e)


class Value:
    """A value of one type: its initializer and the comparisons that check it."""

    def __init__(self, rng, t):
        self.t = t
        self.init, self.checks = self.make(rng, t, "")

    def make(self, rng, t, path):
        if t in SCALARS:
            v = scalar_value(rng, t)
            return v, [(path, v)]
        kw, members, attr = AGGS[t]
        inits, checks = [], []
        if kw == "union":
            want = UNION_CHECK.get(t, members[0][1])
            chosen = [x for x in members if x[1] == want]
        else:
            chosen = members
        for mt, m, count, bits in chosen:
            if count:
                parts = []
                for k in range(count):
                    i, c = self.make(rng, mt, "%s.%s[%d]" % (path, m, k))
                    parts.append(i)
                    checks += c
                inits.append("{ %s }" % ", ".join(parts))
            elif bits:
                v = scalar_value(rng, mt, bits)
                inits.append(v)
                checks.append(("%s.%s" % (path, m), v))
            else:
                i, c = self.make(rng, mt, "%s.%s" % (path, m))
                inits.append(i)
                checks += c
        if kw == "union":
            return "{ .%s = %s }" % (chosen[0][1], inits[0]), checks
        return "{ %s }" % ", ".join(inits), checks

    def decl(self, var):
        return "%s %s = %s;" % (cname(self.t), var, self.init)

    def compare(self, var, test, item):
        return "".join("    if (%s%s != %s) fail(%d, %d);\n" % (var, p, v, test, item)
                       for p, v in self.checks)


# -------------------------------------------------------------- the signatures

class Sig:
    def __init__(self, ret, params, variadic=None, pointer=False):
        self.ret = ret            # type name or None (void)
        self.params = params      # named parameter types
        self.variadic = variadic  # types passed through ..., or None
        self.pointer = pointer


def systematic():
    sigs = []
    every = list(SCALARS) + list(AGGS)
    for t in every:
        sigs.append(Sig(t, [t]))
        sigs.append(Sig(t, ["l"] * 5 + [t, "i"]))
        sigs.append(Sig(None, ["i"] * 6 + [t, "c"]))
        sigs.append(Sig("d", ["d"] * 7 + [t, "d"]))
        sigs.append(Sig(t, ["d"] * 8 + [t, "f", t]))
    for t in VARIADIC:
        sigs.append(Sig("i", ["i"], [t]))
        sigs.append(Sig("i", ["i"], ["l"] * 5 + [t, "i"]))
        sigs.append(Sig("i", ["i"], ["d"] * 7 + [t, "d", t]))
    return sigs


def randomized(rng, n):
    every = list(SCALARS) + list(AGGS)
    sigs = []
    for k in range(n):
        ret = rng.choice(every + [None])
        params = [rng.choice(every) for _ in range(rng.randrange(1, 17))]
        sigs.append(Sig(ret, params))
    for k in range(n // 3):
        # the last named parameter must keep its type under the default argument
        # promotions (C17 7.16.1.4p4)
        params = [rng.choice(every) for _ in range(rng.randrange(0, 3))]
        params.append(rng.choice(VARIADIC))
        va = [rng.choice(VARIADIC) for _ in range(rng.randrange(1, 13))]
        sigs.append(Sig(rng.choice(every + [None]), params, va))
    return sigs


# --------------------------------------------------------------- the program

COMMON = """/* generated by tests/slopcc/abi_matrix.py */
#include <stdarg.h>
#include <unistd.h>

extern char pool[64];
void fail(int test, int item);
"""


def gen_test(rng, k, sig):
    """(callee text, caller text) for test k."""
    args = [Value(rng, t) for t in sig.params]
    vas = [Value(rng, t) for t in sig.variadic] if sig.variadic else []
    ret = Value(rng, sig.ret) if sig.ret else None
    rspell = cname(sig.ret) if sig.ret else "void"
    plist = ", ".join("%s p%d" % (cname(t), i) for i, t in enumerate(sig.params))
    if sig.variadic is not None:
        plist += ", ..."
    proto = "%s cal%d(%s)" % (rspell, k, plist)
    # the callee
    c = [proto + "\n{\n"]
    if sig.variadic is not None:
        c.append("    va_list ap;\n")
        for i, v in enumerate(vas):
            c.append("    %s v%d;\n" % (cname(v.t), i))
        c.append("    va_start(ap, p%d);\n" % (len(sig.params) - 1))
        for i, v in enumerate(vas):
            c.append("    v%d = va_arg(ap, %s);\n" % (i, cname(v.t)))
        c.append("    va_end(ap);\n")
    for i, a in enumerate(args):
        c.append(a.compare("p%d" % i, k, i))
    for i, v in enumerate(vas):
        c.append(v.compare("v%d" % i, k, 100 + i))
    if ret:
        c.append("    {\n        %s\n        return r;\n    }\n" % ret.decl("r"))
    c.append("}\n")
    # the caller
    r = ["%s;\n" % proto, "static void run%d(void)\n{\n" % k]
    for i, a in enumerate(args):
        r.append("    %s\n" % a.decl("a%d" % i))
    for i, v in enumerate(vas):
        r.append("    %s\n" % v.decl("w%d" % i))
    callee = "cal%d" % k
    if sig.pointer:
        r.append("    %s (*volatile fp)(%s) = cal%d;\n" % (rspell, plist, k))
        callee = "fp"
    call = "%s(%s)" % (callee, ", ".join(["a%d" % i for i in range(len(args))] +
                                        ["w%d" % i for i in range(len(vas))]))
    if ret:
        r.append("    %s r = %s;\n" % (cname(sig.ret), call))
        r.append(ret.compare("r", k, 999))
    else:
        r.append("    %s;\n" % call)
    r.append("}\n")
    return "".join(c), "".join(r)


def generate(parts):
    rng = random.Random(14)
    sigs = systematic()
    for _ in range(parts):
        sigs += randomized(rng, 120)
    for k, s in enumerate(sigs):
        s.pointer = k % 4 == 3
    a = [COMMON, definitions(), "\n/* initialized: the x86-64 emulation of the arm64 development Mac refuses a "
         "program\n * without .data (tests/slopcc/run/runtest.h) */\nchar pool[64] = { 1 };\n"
         "static int failures;\n"]
    b = [COMMON, definitions(), "\n"]
    runs_a, runs_b = [], []
    k = 0
    for s in sigs:
        for direction in (0, 1):
            callee, caller = gen_test(rng, k, s)
            if direction == 0:
                b.append(callee)
                a.append(caller)
                runs_a.append(k)
            else:
                a.append(callee)
                b.append(caller)
                runs_b.append(k)
            k += 1
    a.append("""
static void put(const char *s)
{
    while (*s)
        if (write(1, s++, 1) != 1)
            return;
}

static void put_num(unsigned long v)
{
    char b[24];
    int i = 24;

    do
        b[--i] = (char)('0' + v % 10);
    while ((v /= 10) != 0);
    while (i < 24)
        if (write(1, &b[i++], 1) != 1)
            return;
}

void fail(int test, int item)
{
    failures++;
    if (failures > 50)
        return;
    put("FAIL test ");
    put_num((unsigned long)test);
    put(" item ");
    put_num((unsigned long)item);
    put("\\n");
}

void run_b(void);

int main(void)
{
""")
    a += ["    run%d();\n" % k for k in runs_a]
    a.append("    run_b();\n    put(\"tests \");\n    put_num(%dul);\n    put(\" failures \");\n"
             "    put_num((unsigned long)failures);\n    put(\"\\n\");\n"
             "    return failures != 0;\n}\n" % k)
    b.append("void run_b(void)\n{\n")
    b += ["    run%d();\n" % k for k in runs_b]
    b.append("}\n")
    return "".join(a), "".join(b), len(sigs), k


# ------------------------------------------------------------------ building

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-abi-matrix: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    ")[:4000])
    return ok


def run(args, timeout=TIMEOUT, cwd=ROOT):
    """(status, stdout, stderr) of a child without core dumps; childrun.TIMED_OUT, which
    is no status, on a time-out (test_run_selftest.py checks both)."""
    try:
        p = subprocess.run(args, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout, preexec_fn=childrun._no_core)
    except subprocess.TimeoutExpired:
        return childrun.TIMED_OUT, b"", b"timed out (limit %d s)" % timeout
    return p.returncode, p.stdout, p.stderr


def slopcc(src, obj):
    s = obj[:-2] + ".s"
    rc, _, se = run([SLOPCC, *S_OPT] + INCLUDES + [src, "-o", s])
    if not check(rc == 0 and se == b"", "slopcc -S %s" % src, se.decode("utf-8", "replace")):
        return False
    rc, _, se = run([SLOPCC_UBSAN, *S_OPT] + INCLUDES + [src, "-o", s + ".ubsan.s"])
    with open(os.path.join(ROOT, s), "rb") as f1, \
            open(os.path.join(ROOT, s + ".ubsan.s"), "rb") as f2:
        check(rc == 0 and f1.read() == f2.read(), "slopcc-ubsan -S %s: same assembly" % src,
              se.decode("utf-8", "replace"))
    rc, _, se = run([AS, "--64", "-o", obj, s])
    return check(rc == 0, "as %s" % s, se.decode("utf-8", "replace"))


def gcc(src, obj):
    rc, _, se = run([CC] + CFLAGS + ["-Wno-psabi", "-Wno-packed-not-aligned", "-c", "-o", obj, src])
    return check(rc == 0, "%s -c %s" % (CC, src), se.decode("utf-8", "replace"))


def main():
    parts = int(sys.argv[1]) if len(sys.argv) > 1 else 1
    os.makedirs(WORK, exist_ok=True)
    a, b, nsig, ntests = generate(parts)
    srcs = {}
    for name, text in (("a", a), ("b", b)):
        srcs[name] = os.path.join(WORK, name + ".c")
        with open(srcs[name], "w") as f:
            f.write(text)
    objs = {}
    ok = True
    for name in ("a", "b"):
        objs[("slopcc", name)] = os.path.join(WORK, name + "-slopcc.o")
        objs[("gcc", name)] = os.path.join(WORK, name + "-gcc.o")
        ok = slopcc(srcs[name], objs[("slopcc", name)]) and ok
        ok = gcc(srcs[name], objs[("gcc", name)]) and ok
    if not ok:
        print("slopcc-abi-matrix: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    for ca, cb in (("slopcc", "gcc"), ("gcc", "slopcc"), ("gcc", "gcc"), ("slopcc", "slopcc")):
        tag = "A by %s, B by %s" % (ca, cb)
        exe = os.path.join(WORK, "matrix-%s-%s" % (ca, cb))
        rc, _, se = run([CC] + LDFLAGS + ["-o", exe, START, objs[(ca, "a")], objs[(cb, "b")],
                                          LIBC])
        if not check(rc == 0, "%s: link" % tag, se.decode("utf-8", "replace")):
            continue
        rc, so, se = run([exe])
        want = b"tests %d failures 0\n" % ntests
        how = "" if rc == childrun.TIMED_OUT else "status %d\n" % rc
        check(rc == 0 and so == want, "%s: run" % tag,
              "%s%s%s" % (how, so.decode("utf-8", "replace")[-3000:],
                          se.decode("utf-8", "replace")[-500:]))
    if failures:
        print("slopcc-abi-matrix: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-abi-matrix: PASS (%d signatures, %d calls each run in 4 builds: "
          "%d types, %d of them variadic; %d checks)" %
          (nsig, ntests, len(SCALARS) + len(AGGS), len(VARIADIC), checks))
    return 0


if __name__ == "__main__":
    sys.exit(main())
