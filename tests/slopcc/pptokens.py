"""Preprocessing-token reader for preprocessed C text (slopcc tests, docs/slopcc/README.md).

Splits the output of `slopcc -E` or `gcc -E` into C17 preprocessing tokens so that two
outputs can be compared independently of white space. Line markers (`# 12 "f"` from
GCC, `#line 12 "f"` from slopcc) are dropped; every other line is tokenized, so
`#pragma` lines take part in the comparison. The text must not contain comments (the
preprocessor removed them).
"""

import re

PUNCTUATORS = sorted(
    """%:%: ... <<= >>= -> ++ -- << >> <= >= == != && || *= /= %= += -= &= ^= |= ## <: :>
    <% %> %: [ ] ( ) { } . & * + - ~ ! / % < > ^ | ? : ; = , #""".split(),
    key=len,
    reverse=True,
)

_MARKER = re.compile(r"\s*#\s*(line\b|[0-9])")
_LITERAL = re.compile(r"""(?:u8|[LuU])?"(?:[^"\\\n]|\\.)*"|(?:[LuU])?'(?:[^'\\\n]|\\.)*'""")
_IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
_NUMBER = re.compile(r"\.?[0-9](?:[eEpP][+-]|[A-Za-z0-9_.])*")


def tokens(text):
    """Returns a list of (spelling, output line number) pairs."""
    out = []
    for lineno, line in enumerate(text.split("\n"), 1):
        if _MARKER.match(line):
            continue
        i, n = 0, len(line)
        while i < n:
            c = line[i]
            if c in " \t\v\f\r":
                i += 1
                continue
            m = _LITERAL.match(line, i) or _IDENT.match(line, i) or _NUMBER.match(line, i)
            if m:
                out.append((m.group(0), lineno))
                i = m.end()
                continue
            for p in PUNCTUATORS:
                if line.startswith(p, i):
                    out.append((p, lineno))
                    i += len(p)
                    break
            else:
                out.append((c, lineno))
                i += 1
    return out


def first_difference(a, b):
    """Index of the first differing token of two token lists, or None if equal."""
    for i, (x, y) in enumerate(zip(a, b)):
        if x[0] != y[0]:
            return i
    if len(a) != len(b):
        return min(len(a), len(b))
    return None


def describe(a, b, i, name_a, name_b):
    """A short report of the difference at index i."""
    def around(toks):
        lo = max(0, i - 8)
        return " ".join(t[0] for t in toks[lo:i + 8])

    def at(toks):
        if i < len(toks):
            return "%r (output line %d)" % (toks[i][0], toks[i][1])
        return "end of output"

    return "token %d: %s has %s, %s has %s\n  %s: ... %s ...\n  %s: ... %s ..." % (
        i, name_a, at(a), name_b, at(b), name_a, around(a), name_b, around(b))
