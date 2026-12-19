"""Reading ELF64 little-endian files and System V archives for the slopld tests.

A small, independent reader (written from the gABI, not shared with slopld's C code),
so that the tests do not trust the code they test: sections, symbols, relocations and
program headers of objects and executables, and the members and symbol index of
`ar` archives. Only what the tests need; malformed input raises ValueError.
"""

import struct

SHT_NOBITS = 8
SHT_RELA = 4
SHT_SYMTAB = 2
SHF_WRITE, SHF_ALLOC, SHF_EXECINSTR, SHF_MERGE, SHF_STRINGS = 1, 2, 4, 0x10, 0x20
SHF_TLS = 0x400
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2
STB_LOCAL, STB_GLOBAL, STB_WEAK = 0, 1, 2
STT_NOTYPE, STT_OBJECT, STT_FUNC, STT_SECTION, STT_FILE, STT_TLS = 0, 1, 2, 3, 4, 6
PT_LOAD, PT_TLS, PT_GNU_STACK = 1, 7, 0x6474E551

R_X86_64_64, R_X86_64_PC32, R_X86_64_PLT32, R_X86_64_32, R_X86_64_32S = 1, 2, 4, 10, 11
R_X86_64_GOTTPOFF, R_X86_64_TPOFF32 = 22, 23
RELOC_NAMES = {1: "R_X86_64_64", 2: "R_X86_64_PC32", 4: "R_X86_64_PLT32",
               10: "R_X86_64_32", 11: "R_X86_64_32S", 22: "R_X86_64_GOTTPOFF", 23: "R_X86_64_TPOFF32"}


class Section:
    __slots__ = ("index", "name", "type", "flags", "addr", "offset", "size", "link",
                 "info", "align", "entsize", "data")


class Symbol:
    __slots__ = ("index", "name", "value", "size", "bind", "type", "vis", "shndx")


class Phdr:
    __slots__ = ("type", "flags", "offset", "vaddr", "filesz", "memsz", "align")


class Rela:
    __slots__ = ("offset", "type", "sym", "addend")


class Elf:
    """An ELF64 little-endian x86-64 file (object or executable)."""

    def __init__(self, data, name="?"):
        self.name = name
        self.data = data
        if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
            raise ValueError(f"{name}: not an ELF64 little-endian file")
        (self.type, self.machine, _, self.entry, self.phoff, self.shoff, self.flags,
         _, self.phentsize, self.phnum, self.shentsize, self.shnum,
         self.shstrndx) = struct.unpack_from("<HHIQQQIHHHHHH", data, 16)
        self.sections = []
        for i in range(self.shnum):
            off = self.shoff + 64 * i
            if off + 64 > len(data):
                raise ValueError(f"{name}: section header {i} outside the file")
            s = Section()
            (nm, s.type, s.flags, s.addr, s.offset, s.size, s.link, s.info, s.align,
             s.entsize) = struct.unpack_from("<IIQQQQIIQQ", data, off)
            s.index = i
            s.name = nm
            if s.type == SHT_NOBITS:
                s.data = b""
            else:
                if s.offset + s.size > len(data):
                    raise ValueError(f"{name}: section {i} outside the file")
                s.data = data[s.offset:s.offset + s.size]
            self.sections.append(s)
        if self.shnum:
            names = self.sections[self.shstrndx].data
            for s in self.sections:
                s.name = cstr(names, s.name)
        self.phdrs = []
        for i in range(self.phnum):
            p = Phdr()
            (p.type, p.flags, p.offset, p.vaddr, _, p.filesz, p.memsz,
             p.align) = struct.unpack_from("<IIQQQQQQ", data, self.phoff + 56 * i)
            self.phdrs.append(p)
        self.symbols = []
        self.first_global = 0
        for s in self.sections:
            if s.type == SHT_SYMTAB:
                strs = self.sections[s.link].data
                self.first_global = s.info
                for i in range(s.size // 24):
                    y = Symbol()
                    nm, info, other, y.shndx, y.value, y.size = struct.unpack_from(
                        "<IBBHQQ", s.data, 24 * i)
                    y.index = i
                    y.name = cstr(strs, nm)
                    y.bind, y.type, y.vis = info >> 4, info & 15, other & 3
                    self.symbols.append(y)

    def section(self, name):
        for s in self.sections:
            if s.name == name:
                return s
        return None

    def relas(self, target_index):
        """Relocations applying to section `target_index`."""
        out = []
        for s in self.sections:
            if s.type == SHT_RELA and s.info == target_index:
                for i in range(s.size // 24):
                    r = Rela()
                    r.offset, info, r.addend = struct.unpack_from("<QQq", s.data, 24 * i)
                    r.type, r.sym = info & 0xFFFFFFFF, info >> 32
                    out.append(r)
        return out

    def symbol(self, name):
        """The global (or only) symbol called `name`."""
        found = [y for y in self.symbols if y.name == name]
        glob = [y for y in found if y.bind != STB_LOCAL]
        if glob:
            return glob[0]
        return found[0] if len(found) == 1 else None

    def tls(self):
        """The PT_TLS program header, or None; ValueError if there are several."""
        found = [p for p in self.phdrs if p.type == PT_TLS]
        if len(found) > 1:
            raise ValueError(f"{self.name}: {len(found)} PT_TLS program headers")
        return found[0] if found else None

    def address(self, sym):
        """The address of symbol `sym` of an executable; for a thread-local one, whose
        value is an offset in the PT_TLS segment, its address in the initial image."""
        return sym.value + (self.tls().vaddr if sym.type == STT_TLS else 0)

    def read(self, addr, size):
        """Bytes at a virtual address of an executable, from the segment holding it."""
        if size == 0:
            return b""
        for p in self.phdrs:
            if p.type == PT_LOAD and p.vaddr <= addr and addr + size <= p.vaddr + p.memsz:
                rel = addr - p.vaddr
                out = bytearray(size)
                avail = max(0, min(size, p.filesz - rel))
                out[:avail] = self.data[p.offset + rel:p.offset + rel + avail]
                return bytes(out)
        raise ValueError(f"{self.name}: address {addr:#x} (+{size}) is not loaded")


def cstr(table, off):
    end = table.index(b"\0", off)
    return table[off:end].decode("utf-8", "replace")


def read_archive(data, name="?"):
    """Return ([(member name, bytes)], [(symbol, member name)]) of an archive."""
    if data[:8] != b"!<arch>\n":
        raise ValueError(f"{name}: not an archive")
    off, members, index, longnames, offsets = 8, [], [], b"", {}
    raw_index = None
    while off < len(data):
        hdr = data[off:off + 60]
        if len(hdr) < 60 or hdr[58:60] != b"`\n":
            raise ValueError(f"{name}: bad member header at {off}")
        size = int(hdr[48:58].decode().strip())
        body = data[off + 60:off + 60 + size]
        nm = hdr[:16].decode().rstrip(" ")
        if nm == "/":
            raw_index = body
        elif nm == "//":
            longnames = body
        else:
            if nm.startswith("/"):
                start = int(nm[1:])
                nm = longnames[start:longnames.index(b"/\n", start)].decode()
            else:
                nm = nm[:-1]
            offsets[off] = nm
            members.append((nm, body))
        off += 60 + size + (size & 1)
    if raw_index is not None:
        count = struct.unpack_from(">I", raw_index, 0)[0]
        pos = 4 + 4 * count
        for i in range(count):
            at = struct.unpack_from(">I", raw_index, 4 + 4 * i)[0]
            end = raw_index.index(b"\0", pos)
            index.append((raw_index[pos:end].decode(), offsets.get(at)))
            pos = end + 1
    return members, index
