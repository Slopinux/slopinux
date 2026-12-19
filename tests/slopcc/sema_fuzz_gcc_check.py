#!/usr/bin/env python3
"""GCC cross-check of the semantic-analysis fuzz (make slopcc-sema-fuzz; docs/slopcc/README.md §6).

slopcc-sema-fuzz saves every fourth type-directed program it generated in DIR as
pNNNNNN-acc.c (slopcc accepted it) or pNNNNNN-rej.c (rejected; its diagnostics in
pNNNNNN-rej.err). The build compiler judges each one with `-std=c17 -pedantic-errors
-fsyntax-only` (`__int128` through typedefs marked `__extension__`, as ISO C has no
such type; not `-w`, which also silences what -pedantic-errors makes errors), and the
verdicts must agree:

  - a program slopcc accepts, GCC must accept, unless GCC refuses only an integer
    constant expression for an operand that is not evaluated and converts `(char)1e3` or
    has an undefined shift under unary `+`, `-` or `~` (CAUSES: valid by C17 6.6p4, p11 and
    footnote 118); GCC must accept the same program with an equivalent in that place;
  - a program slopcc rejects, GCC must reject, unless every slopcc diagnostic is one of
    the rules where slopcc is stricter than GCC by the owner's decision (STRICT,
    docs/slopcc/README.md §9 "Stricter than GCC") or one of the refusals that are the
    agent's choice and await the owners (AWAITING, D-113 and D-200); both are counted and
    printed by class, apart from each other.

At least MIN_PROGRAMS must be there.

    sema_fuzz_gcc_check.py DIR
"""

import os
import re
import subprocess
import sys

CC = os.environ.get("CC", "gcc")
MIN_PROGRAMS = 2000
TIMEOUT = 300
PRELUDE = ("__extension__ typedef __int128 slop_i128; "
           "__extension__ typedef unsigned __int128 slop_u128;\n")
DIAG = re.compile(r"^[^:]+:\d+: error: (.*)$")

# Where slopcc rejects and GCC accepts because slopcc follows C17 strictly (owner,
# docs/slopcc/README.md §1 item 14 and §9): slopcc's message -> class. Each is counted.
STRICT = [
    (r"^bit-field (?:.* )?has type .* \(only _Bool, int, signed int and unsigned int, "
     r"C17 6\.7\.2\.1p5\)$", "a bit-field of another integer type (6.7.2.1p5)"),
    (r"^floating constant out of the range of the integer type in a constant expression$",
     "an evaluated floating conversion out of range in a constant expression (6.6p4; GCC "
     "folds it with a warning)"),
    (r"^initializer element is not a constant expression \(C17 6\.7\.9p4\)$",
     "a static initializer that is no constant expression by 6.6p6-8 (`1 || x`, "
     "`(_Bool)&x`), which GCC folds (6.6p10)"),
    (r"^(?:incompatible pointer types .* from 'pointer to (?:old-style function\(|"
     r"function\(\) )|invalid operands to binary [!=]= \(have .*'pointer to "
     r"(?:old-style function\(|function\(\) ))",
     "a prototype against a function defined without one, checked by the definition's "
     "parameters (owner, 2026-12-07: C17 6.7.6.3p15 as the text reads)"),
]

# Where slopcc rejects and GCC accepts by the agent's choice, not yet decided by the
# owners: the refusals docs/slopcc/DECISIONS.md D-113 (undefined operations) and D-200
# (atomics) list, and no others. A refused plain integer object, arithmetic value or valid
# memory order is in none of them. The two classes of undefined operations hold only on a
# line where GCC warns about the same operation (GCC_WARNING), so a shift or an overflow
# slopcc wrongly calls undefined still fails.
SHIFT = r"^shift count negative or not less than the width of the type in a constant expression$"
OVERFLOW = r"^integer overflow in a constant expression$"
GCC_WARNING = {SHIFT: r"(?:left|right) shift count >= width of type ",
               OVERFLOW: r"integer overflow in expression "}
AWAITING = [
    (SHIFT, "an evaluated shift by the width or more in a constant expression, which GCC folds "
     "with a warning under a unary operator (6.5.7p3, 6.6p4; D-113)"),
    (OVERFLOW, "an evaluated integer overflow in a constant expression, which GCC folds with a "
     "warning in the condition of ?: (6.5p5, 6.6p4; D-113)"),
    (r"^not supported yet: (?:'(?:\+\+|--)' on an _Atomic object|a compound assignment to an "
     r"_Atomic object|an _Atomic (?:parameter|object as an asm operand|object in a packed "
     r"struct or member)|a function returning an _Atomic type|'va_arg' of an _Atomic type|"
     r"the type '(?:const |volatile )*_Atomic (?:float|double|long double|(?:unsigned )?"
     r"__int128|struct .*|union .*|pointer .*)')",
     "a form of _Atomic that no source uses (D-200)"),
    (r"^not supported yet: (?:__ATOMIC_(?:CONSUME|SEQ_CST) in a call to '__atomic_\w+'$|"
     r"a weak '__atomic_compare_exchange_n'$)",
     "an __atomic_* memory order or a weak exchange that no source uses (D-200)"),
    (r"^argument 1 of '__atomic_\w+' is not a pointer to .*\(has 'pointer to (?:const |volatile )*"
     r"(?:_Atomic .*|_Bool|enum .*|(?:unsigned )?__int128)'\)$|"
     r"^argument 1 of '__atomic_(?:add|sub)_fetch' is .*\(has 'pointer to (?:volatile )?pointer "
     r"to .*'\)$",
     "an __atomic_* object that is _Atomic, a _Bool, an enum or an __int128, or a pointer "
     "to add to (D-200)"),
    (r"^incompatible pointer types converting argument [23] of '__atomic_\w+' to ('[^']*') "
     r"from (?!\1)|"
     r"^incompatible types converting argument [23] of '__atomic_\w+' to (?:'pointer to [^']*' "
     r"from '[^']*'|'[^']*' from 'pointer to [^']*') |"
     r"^converting argument [23] of '__atomic_\w+' to 'pointer to [^']*' from 'pointer to [^']*' "
     r"discards qualifiers ",
     "an __atomic_* value converted between pointer types or between a pointer and an integer "
     "(D-200)"),
    (r"^argument (?:[2356] of '__atomic_\w+' is not (?:an integer constant expression|a memory "
     r"order .*)|4 of '__atomic_compare_exchange_n' is not an integer constant expression)$|"
     r"^memory order (?:__ATOMIC_(?:RELEASE|ACQ_REL) is not valid for argument (?:2 of "
     r"'__atomic_load_n'|6 of '__atomic_compare_exchange_n')|__ATOMIC_(?:CONSUME|ACQUIRE|ACQ_REL) "
     r"is not valid for argument 3 of '__atomic_store_n')$|"
     r"^the failure memory order of '__atomic_compare_exchange_n' is stronger ",
     "an __atomic_* memory order that is not constant or not valid there (D-200)"),
]

# Where slopcc accepts and GCC rejects by the owner's decision of 2026-12-07 (C17 is the
# reference, D-095 item 22): GCC's message -> class. The generator does not produce
# these today; if it does, they are counted, not silent.
OWNER_ACCEPTS = [
    (r"ISO C forbids conversion of (?:function|object) pointer to (?:object|function) "
     r"pointer type", "a cast between a function pointer and `void *`"),
    (r"ISO C forbids qualified function types", "a qualified function type"),
    (r"return type of .main. is not .int.", "`void main`"),
]

# Where GCC rejects and slopcc accepts because GCC is stricter than C17: with
# -pedantic-errors GCC does not take an integer constant expression (or null pointer
# constant) as one when an operand that is not evaluated has one of the two causes below.
# C17 makes it one: 6.6p6 allows the operand, 6.6p4 constrains the value, and by 6.6p11 and
# footnote 118 (`2 || 1 / 0` "is a valid integer constant expression with value one") an
# operand that is not evaluated has none. GCC follows that for other spellings of the
# operand: every error must be one of these messages, and GCC must accept the program with
# the cause replaced by its equivalent. It does not where the operand is evaluated or is no
# constant, or where the line has another error, so slopcc wrongly accepting one of those
# still fails.
GCC_STRICTER = re.compile(r"is not an integer constant expression|makes pointer from "
                          r"integer without a cast|^variably modified .* at file scope$")
GCC_ERROR = re.compile(r"^<stdin>:(\d+):\d+: error: (.*)$")
BINARY = {"+": "(0 + ", "-": "(0 - ", "~": "(-1 ^ "}


def integer_operand(text, lines):
    """The generator's one out-of-range floating constant as an equally undefined integer."""
    return text.replace("(char)1e3", "(char)(1 / 0)")


def binary_operators(text, lines):
    """On the refused lines that have a shift, `(+(E))`, `(-(E))` and `(~(E))`, as the
    generator writes them, as the binary operation of the same type and value."""
    out = text.split("\n")
    for n in lines:
        if "<<" in out[n - 1] or ">>" in out[n - 1]:
            out[n - 1] = re.sub(r"\(([-+~])(?=\()", lambda m: BINARY[m.group(1)], out[n - 1])
    return "\n".join(out)


CAUSES = [("`(char)1e3`", integer_operand),
          ("an undefined shift under unary `+`, `-` or `~`", binary_operators)]


def gcc_ok(text):
    text = re.sub(r"\bunsigned __int128\b", "slop_u128", text)
    text = re.sub(r"\b__int128\b", "slop_i128", text)
    p = subprocess.run([CC, "-std=c17", "-pedantic-errors", "-fsyntax-only", "-x", "c", "-"], input=(PRELUDE + text).encode(), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=TIMEOUT)
    return p.returncode == 0, p.stderr.decode("utf-8", "replace")


def gcc_stricter_causes(text, errors):
    """The causes in CAUSES that explain all of GCC's (line, message) errors, or None."""
    if not errors or not all(GCC_STRICTER.search(e) for _, e in errors):
        return None
    lines = {n for n, _ in errors}
    for causes in (CAUSES[:1], CAUSES[1:], CAUSES):
        changed = text
        for _, equivalent in causes:
            changed = equivalent(changed, lines)
        if changed != text and gcc_ok(changed)[0]:
            return [name for name, _ in causes]
    return None


def gcc_warns(warning, line, gcc_err):
    """True if GCC gives the warning on the line of this diagnostic (PRELUDE is one more)."""
    number = int(line.split(":")[1]) + PRELUDE.count("\n")
    return re.search(r"^<stdin>:%d:\d+: warning: %s" % (number, warning), gcc_err,
                     re.M) is not None


def refusal_classes(diags, gcc_err=""):
    """(list, class) of every diagnostic, or None if one is in neither list."""
    classes = set()
    for line in diags.splitlines():
        m = DIAG.match(line)
        if not m:
            continue
        rule = next(((rules is AWAITING, c, pattern) for rules in (STRICT, AWAITING)
                     for pattern, c in rules if re.search(pattern, m.group(1))), None)
        if rule is None or (rule[2] in GCC_WARNING and
                            not gcc_warns(GCC_WARNING[rule[2]], line, gcc_err)):
            return None
        classes.add(rule[:2])
    return classes or None


def main():
    if len(sys.argv) != 2:
        print("usage: sema_fuzz_gcc_check.py DIR")
        return 2
    d = sys.argv[1]
    names = sorted(n for n in os.listdir(d) if n.endswith(".c"))
    failures = 0
    accepted = rejected = gcc_stricter = 0
    strict = {}    # class -> programs; a program counts in each of its classes
    awaiting = {}
    nstrict = nawaiting = 0
    owner = {}
    stricter = {}
    for n in names:
        path = os.path.join(d, n)
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
        ok, gerr = gcc_ok(text)
        if n.endswith("-acc.c"):
            accepted += 1
            if not ok:
                errors = [(int(m.group(1)) - PRELUDE.count("\n"), m.group(2))
                          for m in map(GCC_ERROR.match, gerr.splitlines()) if m]
                causes = gcc_stricter_causes(text, errors)
                if causes:
                    gcc_stricter += 1
                    for c in causes:
                        stricter[c] = stricter.get(c, 0) + 1
                    continue
                classes = set()
                for _, e in errors:
                    c = next((c for pat, c in OWNER_ACCEPTS if re.search(pat, e)), None)
                    if c is None:
                        classes = None
                        break
                    classes.add(c)
                if errors and classes:
                    for c in classes:
                        owner[c] = owner.get(c, 0) + 1
                    continue
                failures += 1
                print("slopcc-sema-fuzz: FAIL: slopcc accepted %s, %s rejects it:\n%s" %
                      (path, CC, gerr[:2000]))
            continue
        rejected += 1
        if ok:
            with open(path[:-2] + ".err", encoding="utf-8", errors="replace") as f:
                diags = f.read()
            classes = refusal_classes(diags, gerr)
            if classes is None:
                failures += 1
                print("slopcc-sema-fuzz: FAIL: slopcc rejected %s, %s accepts it:\n%s" %
                      (path, CC, diags[:2000]))
            else:
                for waits, c in classes:
                    counts = awaiting if waits else strict
                    counts[c] = counts.get(c, 0) + 1
                if any(waits for waits, _ in classes):
                    nawaiting += 1
                else:
                    nstrict += 1
    if len(names) < MIN_PROGRAMS:
        print("slopcc-sema-fuzz: FAIL: only %d programs for the GCC check, expected at least "
              "%d" % (len(names), MIN_PROGRAMS))
        failures += 1
    for c in sorted(strict):
        print("slopcc-sema-fuzz: rejected by slopcc only, strict by the owner's decision: "
              "%d %s" % (strict[c], c))
    for c in sorted(awaiting):
        print("slopcc-sema-fuzz: rejected by slopcc only, the agent's choice awaiting the "
              "owners: %d %s" % (awaiting[c], c))
    for c in sorted(stricter):
        print("slopcc-sema-fuzz: accepted by slopcc only, gcc is stricter than C17 in an "
              "operand not evaluated: %d %s" % (stricter[c], c))
    for c in sorted(owner):
        print("slopcc-sema-fuzz: accepted by slopcc only, by the owner's decision (C17 is "
              "the reference): %d %s" % (owner[c], c))
    if failures:
        print("slopcc-sema-fuzz: FAIL (GCC check: %d problems)" % failures)
        return 1
    print("slopcc-sema-fuzz: PASS (GCC check: %d saved programs: %d accepted by slopcc, %d "
          "of them also by %s, %d refused by %s only for an operand not evaluated and %d "
          "only by the owner's decision; %d rejected by slopcc, of them %d also by %s, %d "
          "only by slopcc's strict rules and %d by choices awaiting the owners)" %
          (len(names), accepted, accepted - gcc_stricter - sum(owner.values()), CC,
           gcc_stricter, CC, sum(owner.values()), rejected,
           rejected - nstrict - nawaiting, CC, nstrict, nawaiting))
    return 0


if __name__ == "__main__":
    sys.exit(main())
