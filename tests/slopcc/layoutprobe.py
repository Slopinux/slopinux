"""GCC as the oracle for what `slopcc --dump-types` computed (tests/slopcc, D-113).

From the dump of a translation unit (slopcc/tdump.c) this module builds probes that
the build compiler checks on the same translation unit:

  - every file-scope struct and union that can be named (by tag, or through a typedef
    of an anonymous one): `sizeof`, `_Alignof` and `__builtin_offsetof` of every named
    member, members of anonymous members included, as _Static_assert;
  - every bit-field: its first bit and width, which offsetof cannot give. An object
    `union { T s; unsigned char b[sizeof(T)]; }` is initialized with the bit-field set
    to all ones and put in the section .slopprobe; the object file's bytes show which
    bits GCC used (read with objcopy and readelf, no program is run);
  - every enumerator's value and every tagged enum's compatible integer type;
  - the type of every file-scope object, function and typedef (as parse_sources.py
    does for the parser, here with the types semantic analysis completed: array
    lengths from initializers, composite types).

Things that cannot be named from file scope (tags defined in a block, anonymous tags
used by no typedef, two anonymous tags on one line) are counted as not compared.
"""

import os
import re
import subprocess
import tempfile

import treetypes

TAG = re.compile(r"^(struct|union) (\S+)@(\S+): size (\d+), align (\d+)")
MEMBER = re.compile(r"^  member \S+ (\S+): (.*) @(\d+)(?:\.(\d+):(\d+))?$")
ENUM = re.compile(r"^enum (\S+)@(\S+): (int|unsigned int)$")
ENUMERATOR = re.compile(r"^  enumerator \S+ (\w+) = (-?\d+)$")
DECL = re.compile(r"^(var|function|typedef|definition) \S+ (\w+): (.*)$")
ANON_REF = re.compile(r"^(struct|union) @(\S+)$")
SPECIFIERS = re.compile(r"^(?:extern |static |auto |register |_Thread_local |inline |"
                        r"_Noreturn |_Alignas\([^()]*(?:\([^()]*\)[^()]*)*\) )*")


class Tag:
    def __init__(self, kind, name, loc, size, align):
        self.kind, self.name, self.loc = kind, name, loc
        self.size, self.align = int(size), int(align)
        self.members = []   # (name, type text, offset, bit, width)
        self.used = False
        self.spelling = None


def strip_flags(rest):
    if rest.endswith("]") and " [" in rest:
        rest = rest[:rest.rindex(" [")]
    return SPECIFIERS.sub("", rest)


def parse(dump):
    """Tags (in order), enums, enumerators and declarations of the file scope."""
    tags, enums, enumerators, decls = [], [], [], []
    current = None
    for line in dump.splitlines():
        if not line.startswith(" "):
            current = None
            m = TAG.match(line)
            if m:
                current = Tag(*m.groups())
                tags.append(current)
                continue
            m = ENUM.match(line)
            if m:
                enums.append(m.groups())
                current = "enum"
                continue
            m = DECL.match(line)
            if m:
                decls.append(m.groups())
            continue
        if current == "enum":
            m = ENUMERATOR.match(line)
            if m:
                enumerators.append(m.groups())
        elif isinstance(current, Tag):
            m = MEMBER.match(line)
            if m:
                name, ty, off, bit, width = m.groups()
                current.members.append((name, ty, int(off), None if bit is None else int(bit),
                                        None if width is None else int(width)))
    return tags, enums, enumerators, decls


def flatten(tag, tags, index, base=0):
    """(path, type, offset, bit, width) of every named member reachable by name; None
    if an anonymous member cannot be matched to its definition."""
    out = []
    for name, ty, off, bit, width in tag.members:
        if name != "(anonymous)":
            out.append((name, ty, base + off, bit, width))
            continue
        if bit is not None:
            continue  # unnamed bit-field
        m = ANON_REF.match(ty)
        if not m:
            return None
        cands = [t for t in tags[:index] if t.name == "(anonymous)" and t.loc == m.group(2)
                 and t.kind == m.group(1) and not t.used]
        if len(cands) != 1:
            return None
        inner = cands[0]
        inner.used = True
        sub = flatten(inner, tags, tags.index(inner), base + off)
        if sub is None:
            return None
        out.extend(sub)
    return out


def probes(dump, done, prefix):
    """C text to append to the translation unit, the bit-field probes
    [(symbol, key, expected first bit, width)], checks and skips."""
    tags, enums, enumerators, decls = parse(dump)
    asserts, bitprobes, skipped = [], [], []
    checks = 0
    typedef_of = {}
    for word, name, rest in decls:
        rest = strip_flags(rest)
        if word == "typedef":
            m = ANON_REF.match(rest)
            if m:
                typedef_of.setdefault((m.group(1), m.group(2)), []).append(name)
        elif word == "var":
            # an object of the anonymous type, or an array of or pointer to it:
            # __typeof__(NAME[0]) or __typeof__(*NAME) names the type
            expr, quals = name, ""
            while True:
                m = re.match(r"^((?:const |volatile )*)(array\[\d+\] of |pointer to )", rest)
                if not m:
                    break
                expr = "%s[0]" % expr if m.group(2).startswith("array") else "*%s" % expr
                rest = rest[m.end():]
            m = re.match(r"^((?:const |volatile )*)(struct|union) @(\S+)$", rest)
            if m:
                typedef_of.setdefault((m.group(2), m.group(3)), []).append(
                    "__typeof__(%s)" % expr)
    for i, tag in enumerate(tags):
        if tag.name != "(anonymous)":
            tag.spelling = "%s %s" % (tag.kind, tag.name)
    def unique_anon(kind, loc):
        same = [t for t in tags if t.name == "(anonymous)" and t.loc == loc and t.kind == kind]
        return same[0] if len(same) == 1 else None

    for tag in tags:
        if tag.name == "(anonymous)":
            names = typedef_of.get((tag.kind, tag.loc), [])
            if names and unique_anon(tag.kind, tag.loc) is tag:
                tag.spelling = names[0]
    # anonymous types of named members: __typeof__(((PARENT *)0)->member)
    changed = True
    while changed:
        changed = False
        for tag in tags:
            if tag.spelling is None:
                continue
            for name, ty, off, bit, width in tag.members:
                m = ANON_REF.match(ty)
                if name == "(anonymous)" or not m:
                    continue
                inner = unique_anon(m.group(1), m.group(2))
                if inner is not None and inner.spelling is None:
                    inner.spelling = "__typeof__(((%s *)0)->%s)" % (tag.spelling, name)
                    changed = True
    for i, tag in enumerate(tags):
        if tag.spelling is None:
            continue
        flat = flatten(tag, tags, i)  # marks the anonymous members it reaches as used
        if flat is None:
            tag.spelling = None
            continue
        key = ("layout", tag.spelling, tag.size, tag.align, tuple(flat))
        if key in done:
            continue
        done.add(key)
        x = tag.spelling
        asserts.append("_Static_assert(sizeof(%s) == %d, \"slopcc sizeof %s\");" % (x, tag.size, x))
        asserts.append("_Static_assert(_Alignof(%s) == %d, \"slopcc _Alignof %s\");" % (x, tag.align, x))
        checks += 2
        for path, ty, off, bit, width in flat:
            if bit is None:
                asserts.append("_Static_assert(__builtin_offsetof(%s, %s) == %d, "
                               "\"slopcc offsetof %s.%s\");" % (x, path, off, x, path))
                checks += 1
            else:
                sym = "%s_%d" % (prefix, len(bitprobes))
                value = "1" if ty == "_Bool" else "-1"
                asserts.append("__attribute__((section(\".slopprobe\"), used)) const union { %s s; "
                               "unsigned char b[sizeof(%s)]; } %s = { .s.%s = %s };"
                               % (x, x, sym, path, value))
                bitprobes.append((sym, "%s.%s" % (x, path), off * 8 + bit, width))
                checks += 1
    for tag in tags:
        if tag.spelling is None and not tag.used:
            skipped.append("%s %s@%s (cannot be named at file scope)" % (tag.kind, tag.name, tag.loc))
    for name, loc, under in enums:
        if name == "(anonymous)":
            continue
        key = ("enum", name, under)
        if key in done:
            continue
        done.add(key)
        asserts.append("_Static_assert(__builtin_types_compatible_p(enum %s, %s), "
                       "\"slopcc enum %s is %s\");" % (name, under, name, under))
        checks += 1
    for name, value in enumerators:
        key = ("enumerator", name, value)
        if key in done:
            continue
        done.add(key)
        asserts.append("_Static_assert(%s == %s, \"slopcc %s\");" %
                       (name, value if value != "-2147483648" else "(-2147483647 - 1)", name))
        checks += 1
    for word, name, rest in decls:
        rest = strip_flags(rest)
        if ANON_REF.match(rest) and word == "typedef":
            continue  # compared through the layout of the tag, named by this typedef
        # A va_list parameter is adjusted to a pointer to GCC's unnamable
        # struct __va_list_tag; in a parameter, __builtin_va_list is the same type.
        rest = rest.replace("pointer to struct __va_list_tag", "__builtin_va_list")
        try:
            ctype = treetypes.c_type(rest)
        except (treetypes.Unsupported, ValueError):
            skipped.append("%s %s: %s (type not expressible)" % (word, name, rest))
            continue
        key = ("decl", word == "typedef", name, ctype)
        if key in done:
            continue
        done.add(key)
        expr = name if word == "typedef" else "__typeof__(%s)" % name
        asserts.append("_Static_assert(__builtin_types_compatible_p(%s, %s), \"slopcc type of %s\");"
                       % (expr, ctype, name))
        checks += 1
    return "\n".join(asserts) + "\n", bitprobes, checks, skipped


def bits_of(data):
    """(first set bit, number of set bits) of a byte string, little-endian bit order."""
    first, count = None, 0
    for i, byte in enumerate(data):
        for b in range(8):
            if byte >> b & 1:
                count += 1
                if first is None:
                    first = i * 8 + b
    return first, count


def gcc_check(cc, preprocessed, text, bitprobes, flags, cwd, timeout=300):
    """Compiles the translation unit with the probes; returns a list of problems."""
    source = preprocessed + b"\n" + text.encode()
    if not bitprobes:
        p = subprocess.run([cc, "-fsyntax-only", "-w"] + flags + ["-x", "c", "-"], cwd=cwd,
                           input=source, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout)
        return [] if p.returncode == 0 else [p.stderr.decode("utf-8", "replace")[:3000]]
    with tempfile.TemporaryDirectory() as tmp:
        obj = os.path.join(tmp, "probe.o")
        binary = os.path.join(tmp, "probe.bin")
        p = subprocess.run([cc, "-c", "-w"] + flags + ["-x", "c", "-", "-o", obj], cwd=cwd,
                           input=source, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout)
        if p.returncode != 0:
            return [p.stderr.decode("utf-8", "replace")[:3000]]
        q = subprocess.run(["objcopy", "-O", "binary", "--only-section=.slopprobe", obj, binary],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
        r = subprocess.run(["readelf", "-sW", obj], stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=timeout)
        if q.returncode != 0 or r.returncode != 0:
            return ["objcopy or readelf failed: " + (q.stderr + r.stderr).decode("utf-8", "replace")]
        with open(binary, "rb") as f:
            data = f.read()
        symbols = {}
        for line in r.stdout.decode("utf-8", "replace").splitlines():
            parts = line.split()
            if len(parts) >= 8 and parts[7].startswith("__slopprobe"):
                # readelf prints large sizes in hexadecimal ("0x340c0")
                symbols[parts[7]] = (int(parts[1], 16), int(parts[2], 0))
        problems = []
        for sym, what, first, width in bitprobes:
            if sym not in symbols:
                problems.append("bit-field probe %s (%s) missing from the object" % (sym, what))
                continue
            value, size = symbols[sym]
            got_first, got_width = bits_of(data[value:value + size])
            if (got_first, got_width) != (first, width):
                problems.append("bit-field %s: slopcc puts it at bit %d, width %d; %s at bit %s, "
                                "width %d" % (what, first, width, cc, got_first, got_width))
        return problems
