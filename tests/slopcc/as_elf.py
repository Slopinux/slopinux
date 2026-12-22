"""ELF64 relocatable objects for the slopas tests: a reader and the normalising
comparison of docs/slopcc/README.md §11 ("Comparison with GNU as").

Two objects match when they have
  - the same ELF header fields (class, data, version, OS/ABI, type, machine, flags),
  - the same sections in the same order with the same name, type, flags, alignment,
    entry size, size (except for string tables), link and info (both as section names) and contents,
  - the same symbols in the same order with the same name, binding, type,
    visibility, section (by name), value and size,
  - the same relocations in the same order with the same offset, type, symbol (by
    name, or by section name for a section symbol) and addend.
Not compared: file offsets of the sections and of the header table, and the bytes of
.strtab and .shstrtab (GNU as lets a name that ends another name point into it, slopas
writes each name once); the names they hold are compared through the sections and
symbols that use them. .symtab and .rela.* are compared entry by entry as above, not
byte by byte, since they hold string-table offsets.
"""

import struct

SHT_SYMTAB, SHT_STRTAB, SHT_RELA, SHT_NOBITS = 2, 3, 4, 8


class ElfError(Exception):
    pass


def _cstr(data, off):
    if off >= len(data):
        raise ElfError("string offset %d out of range" % off)
    end = data.index(b"\0", off)
    return data[off:end].decode("latin-1")


class Section:
    pass


class Obj:
    def __init__(self, data):
        if len(data) < 64 or data[:4] != b"\x7fELF":
            raise ElfError("not an ELF file")
        (self.ident, self.type, self.machine, self.version, _entry, _phoff, shoff,
         self.flags, ehsize, _phentsize, _phnum, shentsize, shnum,
         shstrndx) = struct.unpack_from("<16sHHIQQQIHHHHHH", data, 0)
        if self.ident[4] != 2 or self.ident[5] != 1 or shentsize != 64:
            raise ElfError("not a little-endian ELF64 file")
        self.sections = []
        for i in range(shnum):
            s = Section()
            (s.name_off, s.type, s.flags, _addr, s.offset, s.size, s.link, s.info,
             s.align, s.entsize) = struct.unpack_from("<IIQQQQIIQQ", data, shoff + 64 * i)
            if s.type == SHT_NOBITS:
                s.data = b""
            else:
                s.data = data[s.offset:s.offset + s.size]
                if len(s.data) != s.size:
                    raise ElfError("section %d beyond the end of the file" % i)
            s.index = i
            self.sections.append(s)
        shstr = self.sections[shstrndx].data
        for s in self.sections:
            s.name = _cstr(shstr, s.name_off) if s.index else ""
        self.symbols = []
        self.symtab = None
        for s in self.sections:
            if s.type == SHT_SYMTAB:
                self.symtab = s
                strtab = self.sections[s.link].data
                for k in range(s.size // 24):
                    name, info, other, shndx, value, size = struct.unpack_from(
                        "<IBBHQQ", s.data, 24 * k)
                    self.symbols.append({
                        "name": _cstr(strtab, name), "bind": info >> 4,
                        "type": info & 15, "vis": other & 3, "shndx": shndx,
                        "value": value, "size": size})
        self.relocs = {}
        for s in self.sections:
            if s.type == SHT_RELA:
                rels = []
                for k in range(s.size // 24):
                    off, info, addend = struct.unpack_from("<QQq", s.data, 24 * k)
                    rels.append((off, info & 0xffffffff, info >> 32, addend))
                self.relocs[s.name] = rels

    def secname(self, idx):
        if idx == 0:
            return "UNDEF"
        if idx == 0xfff1:
            return "ABS"
        if idx == 0xfff2:
            return "COMMON"
        if idx < len(self.sections):
            return self.sections[idx].name
        return "#%d" % idx

    def sym_key(self, k):
        s = self.symbols[k]
        if s["type"] == 3:  # STT_SECTION
            return "[section %s]" % self.secname(s["shndx"])
        return s["name"]


def describe_symbol(o, k):
    s = o.symbols[k]
    return ("%s bind=%d type=%d vis=%d sec=%s value=%#x size=%d" %
            (o.sym_key(k), s["bind"], s["type"], s["vis"], o.secname(s["shndx"]),
             s["value"], s["size"]))


def compare(a, b, limit=10):
    """Differences between objects a (reference) and b, as a list of strings."""
    out = []

    def diff(msg):
        if len(out) < limit:
            out.append(msg)

    for f in ("ident", "type", "machine", "version", "flags"):
        if getattr(a, f) != getattr(b, f):
            diff("ELF header %s: %r != %r" % (f, getattr(a, f), getattr(b, f)))
    na = [s.name for s in a.sections]
    nb = [s.name for s in b.sections]
    if na != nb:
        diff("sections: %s != %s" % (na, nb))
        return out
    for sa, sb in zip(a.sections, b.sections):
        for f in ("type", "flags", "align", "entsize", "size"):
            if f == "size" and sa.type == SHT_STRTAB:
                continue
            if getattr(sa, f) != getattr(sb, f):
                diff("section %s %s: %#x != %#x" % (sa.name, f, getattr(sa, f),
                                                     getattr(sb, f)))
        if sa.type in (SHT_RELA, SHT_SYMTAB):
            if a.secname(sa.link) != b.secname(sb.link):
                diff("section %s link differs" % sa.name)
        if sa.type == SHT_RELA and a.secname(sa.info) != b.secname(sb.info):
            diff("section %s info differs" % sa.name)
        if sa.type == SHT_SYMTAB and sa.info != sb.info:
            diff("section %s info (first global): %d != %d" % (sa.name, sa.info, sb.info))
        if sa.type not in (SHT_RELA, SHT_SYMTAB, SHT_STRTAB, SHT_NOBITS) and sa.data != sb.data:
            n = next((i for i in range(min(len(sa.data), len(sb.data)))
                      if sa.data[i] != sb.data[i]), min(len(sa.data), len(sb.data)))
            diff("section %s contents differ at offset %#x: %s != %s" %
                 (sa.name, n, sa.data[n:n + 12].hex(), sb.data[n:n + 12].hex()))
    if len(a.symbols) != len(b.symbols):
        diff("symbol count %d != %d" % (len(a.symbols), len(b.symbols)))
    for k in range(min(len(a.symbols), len(b.symbols))):
        da, db = describe_symbol(a, k), describe_symbol(b, k)
        if da != db:
            diff("symbol %d: %s != %s" % (k, da, db))
    if len(a.symbols) != len(b.symbols):
        sa_ = set(describe_symbol(a, k) for k in range(len(a.symbols)))
        sb_ = set(describe_symbol(b, k) for k in range(len(b.symbols)))
        for d in sorted(sa_ - sb_)[:3]:
            diff("only in reference: %s" % d)
        for d in sorted(sb_ - sa_)[:3]:
            diff("only in slopas: %s" % d)
    for name in sorted(set(a.relocs) | set(b.relocs)):
        ra, rb = a.relocs.get(name, []), b.relocs.get(name, [])
        if len(ra) != len(rb):
            diff("%s: %d != %d relocations" % (name, len(ra), len(rb)))
        for k, (x, y) in enumerate(zip(ra, rb)):
            xa = (x[0], x[1], a.sym_key(x[2]) if x[2] < len(a.symbols) else x[2], x[3])
            yb = (y[0], y[1], b.sym_key(y[2]) if y[2] < len(b.symbols) else y[2], y[3])
            if xa != yb:
                diff("%s[%d]: off=%#x type=%d sym=%s addend=%d != "
                     "off=%#x type=%d sym=%s addend=%d" % ((name, k) + xa + yb))
    return out


def compare_files(ref_path, new_path, limit=10):
    with open(ref_path, "rb") as f:
        a = Obj(f.read())
    with open(new_path, "rb") as f:
        b = Obj(f.read())
    return compare(a, b, limit)


SHT_NAMES = {1: "PROGBITS", 2: "SYMTAB", 3: "STRTAB", 4: "RELA", 7: "NOTE", 8: "NOBITS"}
BIND_NAMES = {0: "LOCAL", 1: "GLOBAL", 2: "WEAK"}
TYPE_NAMES = {0: "NOTYPE", 1: "OBJECT", 2: "FUNC", 3: "SECTION", 4: "FILE", 6: "TLS"}
VIS_NAMES = {0: "", 1: " INTERNAL", 2: " HIDDEN", 3: " PROTECTED"}
RELOC_NAMES = {1: "R_X86_64_64", 2: "R_X86_64_PC32", 4: "R_X86_64_PLT32", 10: "R_X86_64_32",
               11: "R_X86_64_32S", 12: "R_X86_64_16", 14: "R_X86_64_8", 17: "R_X86_64_DTPOFF64",
               22: "R_X86_64_GOTTPOFF", 23: "R_X86_64_TPOFF32"}


def _flags(f):
    s = "".join(c for bit, c in ((2, "A"), (1, "W"), (4, "X"), (16, "M"), (32, "S"),
                                  (64, "I"), (1024, "T")) if f & bit)
    return s or "-"


def dump(o):
    """The object as text: sections with contents (not the string and symbol tables,
    which follow as symbols), symbols and relocations. Used by the hand-written cases
    of tests/slopcc/as/obj."""
    out = []
    for s in o.sections[1:]:
        if s.type in (SHT_SYMTAB, SHT_STRTAB, SHT_RELA):
            continue
        out.append("section %s %s %s align=%d entsize=%d size=%d" %
                   (s.name, SHT_NAMES.get(s.type, str(s.type)), _flags(s.flags), s.align,
                    s.entsize, s.size))
        for off in range(0, len(s.data), 16):
            out.append("  %04x: %s" % (off, s.data[off:off + 16].hex(" ")))
    for k in range(1, len(o.symbols)):
        y = o.symbols[k]
        out.append("symbol %d: %s %s %s%s %s value=%#x size=%d" %
                   (k, o.sym_key(k) or '""', BIND_NAMES.get(y["bind"], str(y["bind"])),
                    TYPE_NAMES.get(y["type"], str(y["type"])), VIS_NAMES[y["vis"]],
                    o.secname(y["shndx"]), y["value"], y["size"]))
    out.append("first global: %d" % (o.symtab.info if o.symtab else 0))
    for name in sorted(o.relocs):
        for off, typ, sym, addend in o.relocs[name]:
            out.append("%s %#x %s %s%+d" % (name, off, RELOC_NAMES.get(typ, str(typ)),
                                             o.sym_key(sym), addend))
    return "\n".join(out) + "\n"
