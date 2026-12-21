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
in the same order. In each block that is left, the locked instructions (`lock ...`,
`xchg`), traps (`ud2`) and fences (`*fence`) are the same in the same order, with the same
mnemonic and non-memory operands, and the same memory operand but for register names and
frame offsets (allocation and frame compaction move those). Plain `mov` instructions that
load from or store to memory outside the frame are compared by mnemonic, direction and
memory operand (registers in memory operands and frame offsets ignored): every store is
kept exactly, in order, and every load that is left appears in the same order with the
same mnemonic and memory operand (a dead plain load may go). Moves to and from frame slots
themselves are not compared here; ir() checks every volatile or ordered access and the
promotion of locals.
"""

import re
import sys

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
SPECIAL = re.compile(r"^\t(lock \w+|xchg\w+|ud2|\w*fence)\b(.*)$")
MOV = re.compile(r"^\t(mov(?:[bwlq]|sbl|zbl|swl|zwl|slq|absq))\t(.*)$")

# General-purpose registers by width, so that allocation changing %rcx to %r10 (or %eax
# to %r8d) is ignored while a width change is not.
REGS = {}
for _names, _class in (
        (["%rax", "%rbx", "%rcx", "%rdx", "%rsi", "%rdi", "%rbp", "%rsp"] +
         ["%%r%d" % i for i in range(8, 16)], "R64"),
        (["%eax", "%ebx", "%ecx", "%edx", "%esi", "%edi", "%ebp", "%esp"] +
         ["%%r%dd" % i for i in range(8, 16)], "R32"),
        (["%ax", "%bx", "%cx", "%dx", "%si", "%di", "%bp", "%sp"] +
         ["%%r%dw" % i for i in range(8, 16)], "R16"),
        (["%al", "%bl", "%cl", "%dl", "%sil", "%dil", "%bpl", "%spl"] +
         ["%%r%db" % i for i in range(8, 16)], "R8")):
    for _name in _names:
        REGS[_name] = _class
REG = re.compile("|".join(sorted(map(re.escape, REGS), key=len, reverse=True)))
FRAME = re.compile(r"-?\d*\(%(rbp|rsp)\)")


def normalize_regs(text):
    return REG.sub(lambda m: "$" + REGS[m.group(0)], text)


def normalize_mem(op):
    """A memory operand with register names and frame slot offsets canonically named."""
    op = FRAME.sub(lambda m: "N(%s)" % m.group(1), op)
    return normalize_regs(op)


def split_operands(text):
    depth, parts, cur = 0, [], ""
    for ch in text:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        parts.append(cur.strip())
    return parts


def is_memory(op):
    return not op.startswith("$") and ("(" in op or op.startswith("%fs:") or "@tpoff" in op)


def mov_token(line):
    """('load' or 'store', canonical instruction) for a mov to/from non-frame memory."""
    m = MOV.match(line)
    if not m:
        return None
    mn, rest = m.group(1), m.group(2)
    parts = split_operands(rest)
    if len(parts) != 2 or not (is_memory(parts[0]) or is_memory(parts[1])):
        return None
    idx = 0 if is_memory(parts[0]) else 1
    if "%rbp" in parts[idx] or "%rsp" in parts[idx]:
        return None  # a frame slot; promotion and allocation move or remove these
    return ("load" if idx == 0 else "store", "%s %s" % (mn, normalize_mem(parts[idx])))


def special_token(line):
    """('special', canonical instruction) for a locked instruction, trap or fence."""
    m = SPECIAL.match(line)
    if not m:
        return None
    op, rest = m.group(1), m.group(2)
    if not rest:
        return ("special", op)
    parts = split_operands(rest.lstrip("\t"))
    shown = [normalize_mem(p) if is_memory(p) else p for p in parts]
    return ("special", "%s\t%s" % (op, ", ".join(shown)))


def asm_token(line):
    return mov_token(line) or special_token(line)


def asm_blocks(text):
    outside, blocks, cur = [], {}, None
    for line in text.split("\n"):
        m = LABEL.match(line)
        if m:
            cur = blocks.setdefault(m.group(1), [])
        elif INSTRUCTION.match(line):
            t = asm_token(line)
            if t and cur is not None:
                cur.append(t)
        else:
            outside.append(line)
            if cur is not None and (line.startswith("\t.") or
                                    (line.endswith(":") and not line.startswith("\t"))):
                cur = None
    return outside, blocks


def is_subsequence(need, have):
    it = iter(have)
    return all(any(x == y for y in it) for x in need)


def asm(before, after):
    out0, b0 = asm_blocks(before)
    out1, b1 = asm_blocks(after)
    problems = []
    if out0 != out1:
        diff = [(x, y) for x, y in zip(out0, out1) if x != y][:1]
        problems.append("the lines that are no instructions changed: %s" %
                        (diff or "%d and %d lines" % (len(out0), len(out1))))
    for label, got in b1.items():
        if label not in b0:
            problems.append("%s: a new block became %s" % (label, got))
            continue
        want = b0[label]
        # A subsequence with every non-load retained can omit only loads.
        if (not is_subsequence(got, want) or
                sum(k != "load" for k, _ in got) != sum(k != "load" for k, _ in want)):
            problems.append("%s: memory operations, traps or fences changed order or "
                            "contents:\n  before: %s\n  after:  %s" % (label, want, got))
    return problems


def selftest():
    """Checks asm() on small texts; (problems, number of cases)."""
    def text(body):
        body = body + "\n" if body else ""
        return ("\t.text\n\t.globl\tf\n\t.type\tf, @function\nf:\n"
                "\tpushq\t%rbp\n\tmovq\t%rsp, %rbp\n.LB0:\n" + body +
                "\tret\n\t.size\tf, .-f\n")

    # (name, before body, after body, must be reported)
    cases = [
        ("unchanged", "\tmovl\tg(%rip), %eax\n\tlock xaddl\t%eax, (%rcx)",
         "\tmovl\tg(%rip), %eax\n\tlock xaddl\t%eax, (%rcx)", False),
        ("allocated address register", "\tlock xaddl\t%eax, (%rcx)",
         "\tlock xaddl\t%eax, (%r10)", False),
        ("allocated load destination", "\tmovl\tg(%rip), %eax",
         "\tmovl\tg(%rip), %r8d", False),
        ("folded store source", "\tmovl\t%eax, g(%rip)",
         "\tmovl\t$1, g(%rip)", False),
        ("moved frame slot offset", "\txchgl\t%eax, -8(%rbp)",
         "\txchgl\t%eax, -4(%rbp)", False),
        ("locked source operand changed", "\tlock xaddl\t%eax, (%rcx)",
         "\tlock xaddl\t%ecx, (%rcx)", True),
        ("locked memory displacement changed", "\tlock xaddl\t%eax, (%rcx)",
         "\tlock xaddl\t%eax, 4(%rcx)", True),
        ("locked memory symbol changed", "\txchgl\t%eax, g(%rip)",
         "\txchgl\t%eax, h(%rip)", True),
        ("locked mnemonic changed", "\tlock cmpxchgl\t%edx, (%rcx)",
         "\tlock cmpxchgq\t%rdx, (%rcx)", True),
        ("trap removed", "\tud2", "", True),
        ("fence mnemonic changed", "\tmfence", "\tlfence", True),
        ("store across fence", "\tmovq\t%rax, g(%rip)\n\tmfence",
         "\tmfence\n\tmovq\t%rax, g(%rip)", True),
        ("load across store", "\tmovl\tg(%rip), %eax\n\tmovl\t%eax, h(%rip)",
         "\tmovl\t%eax, h(%rip)\n\tmovl\tg(%rip), %eax", True),
        ("store across lock", "\tmovq\t%rax, g(%rip)\n\tlock addl\t$1, h(%rip)",
         "\tlock addl\t$1, h(%rip)\n\tmovq\t%rax, g(%rip)", True),
        ("store mnemonic changed", "\tmovl\t%eax, g(%rip)",
         "\tmovq\t%rax, g(%rip)", True),
        ("store memory operand changed", "\tmovl\t%eax, g(%rip)",
         "\tmovl\t%eax, h(%rip)", True),
        ("store split into two", "\tmovq\t%rax, (%rcx)",
         "\tmovl\t%eax, (%rcx)\n\tmovl\t$0, 4(%rcx)", True),
        ("store removed", "\tmovl\t%eax, g(%rip)", "", True),
        ("load mnemonic changed", "\tmovzbl\tg(%rip), %eax",
         "\tmovsbl\tg(%rip), %eax", True),
        ("load memory operand changed", "\tmovl\tg(%rip), %eax",
         "\tmovl\th(%rip), %eax", True),
        ("loads reordered", "\tmovl\tg(%rip), %eax\n\tmovl\th(%rip), %ecx",
         "\tmovl\th(%rip), %ecx\n\tmovl\tg(%rip), %eax", True),
        ("dead load removed", "\tmovl\tg(%rip), %eax\n\tmovl\th(%rip), %ecx",
         "\tmovl\tg(%rip), %eax", False),
        ("load duplicated", "\tmovl\tg(%rip), %eax",
         "\tmovl\tg(%rip), %eax\n\tmovl\tg(%rip), %ecx", True),
    ]
    problems = []
    for name, before, after, bad in cases:
        found = asm(text(before), text(after))
        if bool(found) != bad:
            problems.append("%s: %s, got %s" %
                            (name, "expected a problem" if bad else "expected none",
                             found or "none"))
    before = text("\tmovl\t%eax, g(%rip)")
    found = asm(before, before.replace("\t.globl\tf", "\t.globl\tg"))
    if not found:
        problems.append("a line outside functions changed: expected a problem")
    return problems, len(cases) + 1


if __name__ == "__main__":
    problem_list, n = selftest()
    for p in problem_list:
        print("slopcc-optkeep-selftest: FAIL: " + p)
    if problem_list:
        print("slopcc-optkeep-selftest: FAIL (%d of %d cases)" % (len(problem_list), n))
        sys.exit(1)
    print("slopcc-optkeep-selftest: PASS (%d cases)" % n)
