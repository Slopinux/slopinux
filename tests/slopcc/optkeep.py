"""What slopcc -O1 may not touch, checked by comparing it with the unoptimised output
(14l, docs/slopcc/README.md §18 "Atomic and thread-local objects").

ir(before, after): the problems in the --dump-ir text `after` of a translation unit
optimised with -O1 (or some of its transformations), given the text `before` of the same
unit without optimisation. Both lower the same tree, so they have the same functions and
block numbers. In every block that is left, the operations below must be the same ones in
the same order, word for word but for the vreg numbers (so with the same size, order,
`volatile` and object):

  - loads and stores with a memory order or `volatile`, xchg, xadd, cmpxchg;
  - every other store, but for those to a frame slot that was promoted to a vreg;
  - calls, block operations (zero, copymem, copyn), va_start, __asm__ statements;
  - traps, reads of the thread pointer, parameters stored into a frame slot.

A block may go only when no jump is left to it, and a block's last instruction may change
only into a jump to one of its targets. What stands outside functions (data, __asm__)
must be the same text at the same place.

asm(before, after): the same for the assembly text: every line that is no instruction of
a function (symbols, sections, data, labels of an __asm__ outside a function) is the same
in the same order, and each block that is left has the same locked instructions and traps,
in order.
"""

import re

KEPT = re.compile(
    r"^(?:v\d+:\w+ = )?(?:(?:load|store)\.\d+[sz]?(?: volatile)?(?: \w+)? \[|store\.|xchg\.|"
    r"xadd\.|cmpxchg\.|param \[|call |zero |copymem |copyn |vastart |asm |trap$|threadptr$)")
PLAIN_LOAD = re.compile(r"^v\d+:\w+ = load\.\d+[sz]? \[")
SLOT_STORE = re.compile(r"^store\.\d+ \[slot(\d+)\+0\]")
PROMOTED = re.compile(r"^  slot (\d+) .*, promoted to v\d+$")
BLOCK = re.compile(r"^  B(\d+):$")
JUMP = re.compile(r"^(?:jmp|br|brcmp|ret)\b")


def split_functions(text):
    """(the lines outside functions, {name: (lines of its slots, {block: [lines]})})."""
    outside, functions = [], {}
    slots, blocks, cur = None, None, None
    for line in text.split("\n"):
        m = re.match(r"^function (\S+) ", line)
        if m:
            slots, blocks, cur = [], {}, None
            functions[m.group(1)] = (slots, blocks)
            outside.append("function " + m.group(1))
        elif blocks is None or not line.startswith("  ") or line.startswith("  bytes") or \
                line.startswith("  zero") or line.startswith("  addr"):
            blocks = None if not line.startswith("  ") else blocks
            outside.append(line)
        elif BLOCK.match(line):
            cur = blocks.setdefault(int(BLOCK.match(line).group(1)), [])
        elif cur is None:
            slots.append(line)
        elif line.startswith("    "):
            cur.append(line.strip())
    return outside, functions


def kept(lines, promoted):
    """The operations of a block that must stay, without their vreg numbers."""
    out = []
    for l in lines:
        if not KEPT.match(l) or PLAIN_LOAD.match(l):
            continue
        m = SLOT_STORE.match(l)
        if m and m.group(1) in promoted:
            continue
        out.append(re.sub(r"\bv\d+\b", "v", l))
    return out


def targets(line):
    return set(re.findall(r"\bB(\d+)\b", line))


def ir(before, after):
    problems = []
    out0, f0 = split_functions(before)
    out1, f1 = split_functions(after)
    if out0 != out1:
        problems.append("what stands outside functions, or the order of functions, changed")
    for name, (_, blocks0) in f0.items():
        if name not in f1:
            problems.append("%s: the function is gone" % name)
            continue
        slots1, blocks1 = f1[name]
        promoted = {m.group(1) for m in map(PROMOTED.match, slots1) if m}
        if min(blocks0) not in blocks1:
            problems.append("%s: the entry block is gone" % name)
        left = set()
        for b, lines in blocks1.items():
            for l in lines:
                left |= targets(l) if JUMP.match(l) or ".trapv" in l else set()
            if b not in blocks0:
                problems.append("%s: new block B%d" % (name, b))
                continue
            want, got = kept(blocks0[b], promoted), kept(lines, promoted)
            if want != got:
                problems.append("%s B%d: the kept operations changed:\n  before: %s\n  after:  %s"
                                % (name, b, want, got))
            t0, t1 = blocks0[b][-1], lines[-1] if lines else ""
            same = re.sub(r"\bv\d+\b", "v", t0) == re.sub(r"\bv\d+\b", "v", t1)
            if not same and not (t1.startswith("jmp ") and targets(t1) <= targets(t0)):
                problems.append("%s B%d: `%s` became `%s`" % (name, b, t0, t1))
        for t in sorted(left - {str(b) for b in blocks1}):
            problems.append("%s: a jump to B%s, which is gone" % (name, t))
    return problems


INSTRUCTION = re.compile(r"^\t[a-z]")
LABEL = re.compile(r"^(\.LB\d+):$")
LOCKED = re.compile(r"^\t(lock \w+|xchg\w|ud2|\w*fence)\b")


def asm_blocks(text):
    outside, blocks, cur = [], {}, None
    for line in text.split("\n"):
        m = LABEL.match(line)
        if m:
            cur = blocks.setdefault(m.group(1), [])
        elif INSTRUCTION.match(line):
            k = LOCKED.match(line)
            if k and cur is not None:
                cur.append(k.group(1))
        else:
            outside.append(line)
    return outside, blocks


def asm(before, after):
    out0, b0 = asm_blocks(before)
    out1, b1 = asm_blocks(after)
    problems = []
    if out0 != out1:
        diff = [(x, y) for x, y in zip(out0, out1) if x != y][:1]
        problems.append("the lines that are no instructions changed: %s" %
                        (diff or "%d and %d lines" % (len(out0), len(out1))))
    for label, got in b1.items():
        want = b0.get(label, ["no such block"])
        if want != got:
            problems.append("%s: %s became %s" % (label, want, got))
    return problems
