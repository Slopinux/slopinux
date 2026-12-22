"""Writing ELF64 x86-64 relocatable objects and `ar` archives for the slopld tests.

The assembler cannot make most malformed or unusual objects, so the tests that need
them build objects here, from the gABI's record layouts (independent of slopld's C
code), and then change single fields of the result. `Obj` lays out the sections in
the order given, then the relocation sections, the symbol table, its string table
and the section name table; `Obj.build()` returns the bytes and the offsets of every
header, so that a test can patch any field afterwards.
"""

import struct

SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_RELA, SHT_NOTE, SHT_NOBITS, SHT_REL = (
    1, 2, 3, 4, 7, 8, 9)
SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR, SHF_TLS = 1, 2, 4, 0x400
STB_LOCAL, STB_GLOBAL, STB_WEAK = 0, 1, 2
STT_NOTYPE, STT_OBJECT, STT_FUNC, STT_SECTION, STT_FILE, STT_TLS = 0, 1, 2, 3, 4, 6
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2

# mov $60, %eax; xor %edi, %edi; syscall: exit(0)
EXIT0 = bytes.fromhex("b83c00000031ff0f05")

# Field offsets within the records, for patching.
EH = {"type": 16, "machine": 18, "version": 20, "entry": 24, "phoff": 32, "shoff": 40,
      "flags": 48, "ehsize": 52, "phentsize": 54, "phnum": 56, "shentsize": 58,
      "shnum": 60, "shstrndx": 62}
EH_SIZE = {"type": 2, "machine": 2, "version": 4, "entry": 8, "phoff": 8, "shoff": 8,
           "flags": 4, "ehsize": 2, "phentsize": 2, "phnum": 2, "shentsize": 2,
           "shnum": 2, "shstrndx": 2}
SH = {"name": (0, 4), "type": (4, 4), "flags": (8, 8), "addr": (16, 8), "offset": (24, 8),
      "size": (32, 8), "link": (40, 4), "info": (44, 4), "align": (48, 8),
      "entsize": (56, 8)}
ST = {"name": (0, 4), "info": (4, 1), "other": (5, 1), "shndx": (6, 2), "value": (8, 8),
      "size": (16, 8)}
FMT = {1: "<B", 2: "<H", 4: "<I", 8: "<Q"}


class Sec:
    def __init__(self, name, type=SHT_PROGBITS, flags=0, data=b"", size=None, align=1,
                 link=0, info=0, entsize=0):
        self.name, self.type, self.flags, self.data = name, type, flags, data
        self.size = len(data) if size is None else size
        self.align, self.link, self.info, self.entsize = align, link, info, entsize


class Sym:
    def __init__(self, name, value=0, size=0, bind=STB_LOCAL, type=STT_NOTYPE, other=0,
                 shndx=SHN_UNDEF):
        self.name, self.value, self.size, self.bind, self.type = name, value, size, bind, type
        self.other, self.shndx = other, shndx


class Built:
    """The bytes of an object and where its headers are."""

    def __init__(self, data, shoff, index, symoff):
        self.data = bytearray(data)
        self.shoff = shoff
        self.index = index      # section name -> section header index
        self.symoff = symoff    # file offset of the symbol table

    def ehdr(self, field, value):
        struct.pack_into(FMT[EH_SIZE[field]], self.data, EH[field], value)
        return self

    def shdr(self, sec, field, value):
        i = self.index[sec] if isinstance(sec, str) else sec
        off, size = SH[field]
        struct.pack_into(FMT[size], self.data, self.shoff + 64 * i + off, value)
        return self

    def sym(self, i, field, value):
        off, size = ST[field]
        struct.pack_into(FMT[size], self.data, self.symoff + 24 * i + off, value)
        return self

    def bytes(self):
        return bytes(self.data)


class Obj:
    """A relocatable object: sections, symbols (locals first) and relocations."""

    def __init__(self):
        self.sections = []
        self.symbols = [Sym("")]
        self.relas = {}       # section name -> [(offset, type, symbol index, addend)]
        self.stack_note = True

    def sec(self, *args, **kw):
        self.sections.append(Sec(*args, **kw))
        return len(self.sections)     # its section header index

    def sym(self, *args, **kw):
        self.symbols.append(Sym(*args, **kw))
        return len(self.symbols) - 1

    def rela(self, sec, offset, type, sym, addend=0):
        self.relas.setdefault(sec, []).append((offset, type, sym, addend))

    def build(self):
        secs = list(self.sections)
        if self.stack_note:
            secs.append(Sec(".note.GNU-stack"))
        index = {s.name: i + 1 for i, s in enumerate(secs)}
        rela_secs = []
        for name, rels in self.relas.items():
            data = b"".join(struct.pack("<QQq", o, (s << 32) | t, a) for o, t, s, a in rels)
            rela_secs.append(Sec(".rela" + name, SHT_RELA, 0x40, data, align=8,
                                 info=index[name], entsize=24))
        secs += rela_secs
        symtab_i = len(secs) + 1
        for s in rela_secs:
            s.link = symtab_i
        strtab = bytearray(b"\0")
        symdata = bytearray()
        first_global = len(self.symbols)
        for i, y in enumerate(self.symbols):
            if i > 0 and y.bind != STB_LOCAL and first_global == len(self.symbols):
                first_global = i
            name = 0
            if y.name:
                name = len(strtab)
                strtab += y.name.encode() + b"\0"
            symdata += struct.pack("<IBBHQQ", name, (y.bind << 4) | y.type, y.other,
                                   y.shndx, y.value, y.size)
        secs.append(Sec(".symtab", SHT_SYMTAB, 0, bytes(symdata), align=8,
                        link=symtab_i + 1, info=first_global, entsize=24))
        secs.append(Sec(".strtab", SHT_STRTAB, 0, bytes(strtab)))
        shstr = bytearray(b"\0")
        names = []
        for s in secs + [Sec(".shstrtab")]:
            names.append(len(shstr))
            shstr += s.name.encode() + b"\0"
        secs.append(Sec(".shstrtab", SHT_STRTAB, 0, bytes(shstr)))
        for s, n in zip(secs, names):
            s.name_off = n
        index.update({s.name: i + 1 for i, s in enumerate(secs)})

        out = bytearray(64)
        offsets = []
        for s in secs:
            if s.type == SHT_NOBITS:
                offsets.append(len(out))
                continue
            align = max(s.align, 1)
            while len(out) % align:
                out.append(0)
            offsets.append(len(out))
            out += s.data
        while len(out) % 8:
            out.append(0)
        shoff = len(out)
        out += bytes(64)
        for s, off in zip(secs, offsets):
            out += struct.pack("<IIQQQQIIQQ", s.name_off, s.type, s.flags, 0, off, s.size,
                               s.link, s.info, s.align, s.entsize)
        out[0:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
        struct.pack_into("<HHIQQQIHHHHHH", out, 16, 1, 62, 1, 0, 0, shoff, 0, 64, 0, 0, 64,
                         len(secs) + 1, len(secs))
        return Built(out, shoff, index, offsets[symtab_i - 1])


def exit_object(name="_start", code=EXIT0, bind=STB_GLOBAL):
    """The smallest object slopld links: `name` in .text, exiting with status 0."""
    o = Obj()
    t = o.sec(".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, code, align=16)
    o.sym(name, 0, len(code), bind, STT_FUNC, shndx=t)
    return o


def archive(members, index=True, long_names=True):
    """A System V / GNU archive of (name, bytes) members; `index` is a list of
    (symbol, member position) pairs, True for none given (an empty index) or False for
    no index member at all."""
    entries = [] if index is True or index is False else index
    table = bytearray()
    hdr_names = []
    for name, _ in members:
        if long_names and len(name) > 15:
            hdr_names.append("/%d" % len(table))
            table += name.encode() + b"/\n"
        else:
            hdr_names.append(name + "/")
    if len(table) % 2:
        table += b"\n"
    syms = b"".join(s.encode() + b"\0" for s, _ in entries)
    isize = 4 + 4 * len(entries) + len(syms)
    isize += isize % 2
    pos = 8 + (60 + isize if index is not False else 0) + (60 + len(table) if table else 0)
    offs = []
    for _, data in members:
        offs.append(pos)
        pos += 60 + len(data) + len(data) % 2
    out = bytearray(b"!<arch>\n")
    if index is not False:
        body = struct.pack(">I", len(entries))
        body += b"".join(struct.pack(">I", offs[m]) for _, m in entries) + syms
        body += b"\0" * (isize - len(body))
        out += ar_header("/", "0", "0", "0", "0", len(body)) + body
    if table:
        out += ar_header("//", "", "", "", "", len(table)) + table
    for (name, data), hn in zip(members, hdr_names):
        out += ar_header(hn, "0", "0", "0", "644", len(data)) + data
        if len(data) % 2:
            out += b"\n"
    return bytes(out)


def ar_header(name, date, uid, gid, mode, size):
    return ("%-16s%-12s%-6s%-6s%-8s%-10d`\n" % (name, date, uid, gid, mode, size)).encode()
