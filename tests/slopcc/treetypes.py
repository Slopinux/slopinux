"""Reading the types of `slopcc --dump-tree` back into C (tests/slopcc).

The dump writes types in words (slopcc/dump.c): `pointer to const char`,
`array[10] of int`, `function(a: int, ...) returning void`, `struct S@3`, `T@1`.
c_type() turns such a type into a C type name, so that GCC can check it
(parse_sources.py). Types it cannot express (array sizes using sizeof, casts or
character constants) raise Unsupported.
"""

import re


class Unsupported(Exception):
    pass


BASES = sorted([
    "void", "_Bool", "char", "signed char", "unsigned char", "short", "unsigned short",
    "int", "unsigned int", "long", "unsigned long", "long long", "unsigned long long",
    "__int128", "unsigned __int128", "float", "double", "long double",
], key=len, reverse=True)
QUALS = ("const ", "volatile ", "restrict ", "_Atomic ")
NAME = re.compile(r"[A-Za-z_][A-Za-z_0-9]*")
REF = re.compile(r"@[^\s()\[\],;]+")
INT_TYPE = re.compile(r"(\d+):(?:unsigned |signed )?(?:long long|long|int|char|short)")


def size_expr(text):
    """An array size from the dump as C: references lose their @LOC, constants
    their type."""
    if "sizeof" in text or "_Alignof" in text or "((" in text or "'" in text or "\"" in text:
        raise Unsupported(text)
    return REF.sub("", INT_TYPE.sub(r"\1", text))


class Reader:
    def __init__(self, text):
        self.s = text
        self.i = 0

    def take(self, word):
        if self.s.startswith(word, self.i):
            self.i += len(word)
            return True
        return False

    def need(self, word):
        if not self.take(word):
            raise ValueError("expected %r at %r" % (word, self.s[self.i:self.i + 40]))

    def balanced(self, close):
        """Text up to the `close` that ends the current bracket."""
        depth, start = 0, self.i
        while self.i < len(self.s):
            c = self.s[self.i]
            if c in "([":
                depth += 1
            elif c in ")]":
                if depth == 0 and c == close:
                    text = self.s[start:self.i]
                    self.i += 1
                    return text
                depth -= 1
            self.i += 1
        raise ValueError("unbalanced %r" % self.s)

    def type(self):
        """A type as a tree: (quals, kind, ...)."""
        quals = []
        while True:
            for q in QUALS:
                if self.take(q):
                    quals.append(q.strip())
                    break
            else:
                break
        if self.take("pointer to "):
            return (quals, "ptr", self.type())
        if self.take("array["):
            size = self.balanced("]")
            self.need(" of ")
            return (quals, "array", size, self.type())
        if self.take("old-style function("):
            self.params()  # the declared parameter types are not part of the type
            self.need(" returning ")
            return (quals, "func", None, self.type())
        if self.take("function("):
            params = None if self.take(")") else self.params()
            self.need(" returning ")
            return (quals, "func", params, self.type())
        for kw in ("struct ", "union ", "enum "):
            if self.take(kw):
                m = NAME.match(self.s, self.i)
                if not m:
                    raise Unsupported("anonymous " + kw)
                self.i = m.end()
                self.skip_ref()
                return (quals, "base", kw + m.group(0))
        for b in BASES:
            if self.s.startswith(b, self.i) and not (
                    self.i + len(b) < len(self.s) and (self.s[self.i + len(b)].isalnum() or
                                                       self.s[self.i + len(b)] == "_")):
                self.i += len(b)
                return (quals, "base", b)
        m = NAME.match(self.s, self.i)
        if not m:
            raise ValueError("no type at %r" % self.s[self.i:self.i + 40])
        self.i = m.end()
        self.skip_ref()
        return (quals, "base", m.group(0))

    def skip_ref(self):
        m = REF.match(self.s, self.i)
        if m:
            self.i = m.end()

    def params(self):
        out, variadic = [], False
        if self.take("void)"):
            return (out, variadic)
        while True:
            if self.take("..."):
                variadic = True
                self.need(")")
                return (out, variadic)
            self.take("register ")
            m = re.compile(r"[A-Za-z_][A-Za-z_0-9]*: ").match(self.s, self.i)
            if m:
                self.i = m.end()
            out.append(self.type())
            if self.take(")"):
                return (out, variadic)
            self.need(", ")


def declarator(t, inner):
    quals, kind = t[0], t[1]
    q = "".join(x + " " for x in quals)
    if kind == "base":
        return "%s%s%s" % (q, t[2], (" " + inner) if inner else "")
    if kind == "ptr":
        base = t[2]
        d = "*" + (" " + " ".join(quals) + " " if quals else "") + inner
        if base[1] in ("array", "func"):
            d = "(" + d + ")"
        return declarator(base, d)
    if kind == "array":
        return declarator(t[3], "%s[%s]" % (inner, size_expr(t[2])))
    if t[2] is None:  # no prototype: () or an old-style definition
        return declarator(t[3], "%s()" % inner)
    params, variadic = t[2]
    ps = [declarator(p, "") for p in params] + (["..."] if variadic else [])
    return declarator(t[3], "%s(%s)" % (inner, ", ".join(ps) if ps else "void"))


def c_type(text):
    """The C type name for a dumped type."""
    r = Reader(text)
    t = r.type()
    if r.i != len(r.s):
        raise ValueError("trailing text %r" % r.s[r.i:])
    return declarator(t, "")
