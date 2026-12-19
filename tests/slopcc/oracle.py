"""GCC as the oracle for the types slopcc reads (tests/slopcc/parse_sources.py).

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
"""

import re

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
