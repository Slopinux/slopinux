"""GCC as the oracle for what slopcc reads and computes: the declared types of the
parser's tree (checks(), for tests/slopcc/parse_sources.py) and the results of semantic
analysis (probes() and gcc_check(), for sema_sources.py and sema_diff.py; below).

From a `slopcc --dump-tree` text, every declaration whose type GCC can be asked about
becomes a check on the preprocessed source:

    _Static_assert(__builtin_types_compatible_p(__typeof__(NAME) *, CTYPE *), "...");

Comparing pointer types keeps the qualifiers of the object and of array elements in
the comparison (__builtin_types_compatible_p ignores top-level qualifiers), and
compares function types as written, not after parameter adjustment. (`__typeof__(NAME)
*`, not `__typeof__(&NAME)`: GCC gives the address of a noreturn function a volatile-
qualified function type. An _Atomic object is the exception: `__typeof__(NAME)` drops
every qualifier of an atomic type, so it is checked through `__typeof__(&NAME)`.)
Checked:

  - file-scope variables and functions (`__typeof__(NAME) *`), typedefs (`NAME *`);
  - members of file-scope structs and unions (`__typeof__(&ACCESS->MEMBER)`), where
    ACCESS reaches the tag: `(struct S *)0` for a named tag, `(T *)0` for an anonymous
    tag named by `typedef ... T`, and the parent's access for an anonymous member.

Everything else is counted, by class, as not checked (`unchecked`), so that the
report is complete: block-scope declarations and the members of block-scope tags
(GCC cannot name them from outside the function), bit-fields (no address), members
of anonymous tags no name reaches, types whose C form cannot be written from the
dump (treetypes.Unsupported: array sizes with sizeof, casts or character constants,
anonymous tags inside a type), the parameters of old-style definitions (their types
are not part of the function type), and every type name inside an expression (casts,
sizeof, _Alignof, compound literals, _Generic associations, va_arg, offsetof).

From a `slopcc --dump-types` text (slopcc/tdump.c), probes() builds what the build
compiler checks on the same translation unit (gcc_check()):

  - every file-scope struct and union that can be named (by tag, or through a typedef
    of an anonymous one): `sizeof`, `_Alignof` and `__builtin_offsetof` of every named
    member, members of anonymous members included, as _Static_assert;
  - every bit-field: its first bit and width, which offsetof cannot give. An object
    `union { T s; unsigned char b[sizeof(T)]; }` is initialized with the bit-field set
    to all ones and put in the section .slopprobe; the object file's bytes show which
    bits GCC used (read with objcopy and readelf, no program is run);
  - every enumerator's value and every tagged enum's compatible integer type;
  - the type of every file-scope object, function and typedef, with the types
    semantic analysis completed (array lengths from initializers, composite types);
  - the value of every `sizeof(TYPE)`, `_Alignof(TYPE)` and
    `__builtin_offsetof(TYPE, MEMBER)` anywhere in the translation unit whose type
    names only file-scope types (the type names in expressions that checks() leaves
    unchecked).

What cannot be named from file scope (tags and typedefs of a block, anonymous tags
used by no typedef, two anonymous tags on one line) is counted as not compared.
"""

import os
import re
import subprocess
import tempfile

import treetypes

SPECIFIERS = re.compile(r"^(?:extern |static |auto |register |_Thread_local |inline |"
                        r"_Noreturn |_Alignas\([^()]*(?:\([^()]*\)[^()]*)*\) )*")
ATOMIC = re.compile(r"(?:const |volatile )*_Atomic ")
DECL = re.compile(r"^(var|function|typedef|definition) \S+ (\w+): (.*)$")
DEFINE = re.compile(r"^define \S+: ((?:struct|union|enum) (?:\w+)?@\S+)( .*)?$")
MEMBER = re.compile(r"^  member \S+ (\w+|\(anonymous\)): (.*)$")
BLOCK_DECL = re.compile(r"^\s+(var|typedef|function|implicit) ")
BLOCK_DEFINE = re.compile(r"^(\s+)define ")
BASE = (r"(?:const |volatile |restrict |_Atomic )*(?:pointer to|array\[|function|old-style|struct |"
        r"union |enum |void|_Bool|char|signed|unsigned|short|int|long|__int128|float|"
        r"double|[A-Za-z_]\w*@[^\s)]+[,)])")
TYPE_NAMES = {
    "casts": re.compile(r"\(\(" + BASE),
    "sizeof": re.compile(r"(?<![(\w])sizeof\("),
    "_Alignof": re.compile(r"_Alignof\("),
    "compound literals": re.compile(r"(?<!\()\(" + BASE + r"[^{}]*\)\{"),
    "_Generic associations": re.compile(r"_Generic\("),
    "va_arg": re.compile(r"__builtin_va_arg\("),
    "offsetof": re.compile(r"__builtin_offsetof\("),
}


def strip_decl(rest):
    """The type in the text after 'NAME: ' of a declaration line."""
    for marker in (" [after: ", " ["):
        if rest.endswith("]") and marker in rest:
            rest = rest[:rest.rindex(marker)]
    return SPECIFIERS.sub("", rest)


def pointer_to(text):
    return treetypes.c_type("pointer to " + text)


def checks(tree):
    """(key, test) pairs for GCC and a dict of unchecked counts by class."""
    out, unchecked = [], {}

    def skip(cls, n=1):
        unchecked[cls] = unchecked.get(cls, 0) + n

    defines = []        # (tag text, [(member name, type text)])
    access = {}         # tag text -> C expression of a pointer to it
    current = None
    for line in tree.splitlines():
        for cls, rx in TYPE_NAMES.items():
            n = len(rx.findall(line))
            if n:
                skip("type names in expressions: " + cls, n)
        if line.startswith(" "):
            m = BLOCK_DEFINE.match(line)
            if m:
                current = None
                skip("block-scope tags (their members)")
                continue
            if BLOCK_DECL.match(line) and not line.startswith("  member "):
                skip("block-scope declarations")
                continue
            m = MEMBER.match(line)
            if current is not None and m:
                current[1].append(m.groups())
            continue
        current = None
        m = DEFINE.match(line)
        if m:
            tag = m.group(1)
            if tag.startswith("enum"):
                continue
            current = (tag, [])
            defines.append(current)
            name = re.match(r"(?:struct|union) (\w+)@", tag)
            if name:
                access[tag] = "((%s %s *)0)" % (tag.split()[0], name.group(1))
            continue
        m = DECL.match(line)
        if not m:
            continue
        word, name, rest = m.groups()
        text = strip_decl(rest)
        if text.startswith("old-style function("):
            skip("parameters of old-style definitions", text.count(": "))
        if word == "typedef" and re.fullmatch(r"(?:struct|union) @\S+", text):
            access.setdefault(text, "((%s *)0)" % name)
        try:
            ctype = pointer_to(text)
        except treetypes.Unsupported:
            skip("declarations not expressible in C from the dump")
            continue
        if word == "typedef":
            out.append((("typedef", name, ctype),
                        "__builtin_types_compatible_p(%s *, %s)" % (name, ctype)))
        elif ATOMIC.match(text):
            out.append((("object", name, ctype),
                        "__builtin_types_compatible_p(__typeof__(&%s), %s)" % (name, ctype)))
        else:
            out.append((("object", name, ctype),
                        "__builtin_types_compatible_p(__typeof__(%s) *, %s)" % (name, ctype)))
    # anonymous members are reached through their parent
    changed = True
    while changed:
        changed = False
        for tag, members in defines:
            if tag not in access:
                continue
            for name, text in members:
                if name == "(anonymous)" and re.fullmatch(r"(?:struct|union) @\S+", text) \
                        and text not in access:
                    access[text] = access[tag]
                    changed = True
    for tag, members in defines:
        named = [(n, t) for n, t in members if n != "(anonymous)"]
        if tag not in access:
            skip("members of anonymous tags no name reaches", len(named))
            continue
        for name, text in named:
            if " : " in text:
                skip("bit-fields")
                continue
            try:
                ctype = pointer_to(strip_decl(text))
            except treetypes.Unsupported:
                skip("members not expressible in C from the dump")
                continue
            out.append(((tag, name, ctype), "__builtin_types_compatible_p(__typeof__(&%s->%s), %s)"
                        % (access[tag], name, ctype)))
    return out, unchecked


# ----------------------------------------------------------------------------
# What semantic analysis computed: `slopcc --dump-types` (14c, D-113)

TAG = re.compile(r"^(struct|union) (\S+)@(\S+): size (\d+), align (\d+)")
TYPES_MEMBER = re.compile(r"^  member \S+ (\S+): (.*) @(\d+)(?:\.(\d+):(\d+))?$")
ENUM = re.compile(r"^enum (\S+)@(\S+): (int|unsigned int)$")
ENUMERATOR = re.compile(r"^  enumerator \S+ (\w+) = (-?\d+)$")
ANON_REF = re.compile(r"^(struct|union) @(\S+)$")


TYPE_VALUE = re.compile(r"^\s+(sizeof|_Alignof) (.+): unsigned long = (\d+)$")
OFFSETOF_VALUE = re.compile(r"^\s+builtin __builtin_offsetof \((.+), ([^,()]+)\): "
                            r"unsigned long = (\d+)$")
REF = re.compile(r"(?<![\w@])([A-Za-z_]\w*@[^\s,)]+)")
TYPEDEF_LINE = re.compile(r"^typedef (\S+) (\w+): ")


def typedef_locs(dump):
    """(word, name, location) of every file-scope typedef."""
    for line in dump.splitlines():
        m = TYPEDEF_LINE.match(line)
        if m:
            yield "typedef", m.group(2), m.group(1)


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


def parse_types(dump):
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
            m = TYPES_MEMBER.match(line)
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
    tags, enums, enumerators, decls = parse_types(dump)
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
    # sizeof, _Alignof and offsetof of type names whose types file scope can name
    file_scope = {"%s@%s" % (t.name, t.loc) for t in tags if t.name != "(anonymous)"}
    file_scope.update("%s@%s" % (n, loc) for n, loc, _ in enums)
    file_scope.update("%s@%s" % (n, loc) for word, n, loc in typedef_locs(dump))
    unnamable = 0
    for line in dump.splitlines():
        m = TYPE_VALUE.match(line)
        if m:
            op, text, member, value = m.group(1), m.group(2), None, m.group(3)
        else:
            m = OFFSETOF_VALUE.match(line)
            if not m:
                continue
            op, text, member, value = "__builtin_offsetof", m.group(1), m.group(2), m.group(3)
        refs = REF.findall(text)
        if "[...]" in (member or "") or any(r not in file_scope for r in refs):
            unnamable += 1
            continue
        try:
            ctype = treetypes.c_type(text)
        except (treetypes.Unsupported, ValueError):
            unnamable += 1
            continue
        expr = "%s(%s)" % (op, ctype) if member is None else "%s(%s, %s)" % (op, ctype, member)
        key = ("value", expr, value)
        if key in done:
            continue
        done.add(key)
        asserts.append("_Static_assert(%s == %s, \"slopcc %s\");" % (expr, value, op))
        checks += 1
    if unnamable:
        skipped.append("sizeof, _Alignof or offsetof of a type not named at file scope "
                       "(%d in one run)" % unnamable)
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
        if word != "typedef" and ATOMIC.match(rest):
            # __typeof__ of an atomic object drops _Atomic; its address keeps it
            expr, ctype = "__typeof__(&%s)" % name, pointer_to(rest)
        else:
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
