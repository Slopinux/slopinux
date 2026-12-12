/*
 * slopld relocation (ld.h), from the x86-64 psABI's relocation table, with S the
 * symbol's address, A the addend and P the address of the field:
 *
 *   R_X86_64_64     word64  S + A
 *   R_X86_64_PC32   word32  S + A - P    signed: -2^31 <= v < 2^31
 *   R_X86_64_PLT32  word32  L + A - P    L = S: a static link has no PLT
 *   R_X86_64_32     word32  S + A        zero-extended: 0 <= v < 2^32
 *   R_X86_64_32S    word32  S + A        sign-extended: -2^31 <= v < 2^31
 *
 * Values are computed modulo 2^64, as the psABI's 64-bit address arithmetic does (and
 * GNU ld and lld): a 32-bit field must hold the result read as an unsigned 64-bit
 * number (R_X86_64_32) or as a signed one (R_X86_64_32S, PC32, PLT32). A value that
 * does not fit is an error naming the file, section, offset and symbol; it is never
 * truncated. Every other relocation type is refused.
 */

#include "elf.h"
#include "ld.h"

/* 1 if v, read as a signed 64-bit number, is in [-2^31, 2^31). */
static int fits_s32(uint64_t v)
{
    return v < 0x80000000u || v >= 0xffffffff80000000u;
}

/* 1 if v is in [0, 2^32). */
static int fits_u32(uint64_t v)
{
    return v <= 0xffffffffu;
}

static const char *const type_names[] = {
    "R_X86_64_NONE", "R_X86_64_64", "R_X86_64_PC32", "R_X86_64_GOT32",
    "R_X86_64_PLT32", "R_X86_64_COPY", "R_X86_64_GLOB_DAT", "R_X86_64_JUMP_SLOT",
    "R_X86_64_RELATIVE", "R_X86_64_GOTPCREL", "R_X86_64_32", "R_X86_64_32S",
    "R_X86_64_16", "R_X86_64_PC16", "R_X86_64_8", "R_X86_64_PC8",
    "R_X86_64_DTPMOD64", "R_X86_64_DTPOFF64", "R_X86_64_TPOFF64", "R_X86_64_TLSGD",
    "R_X86_64_TLSLD", "R_X86_64_DTPOFF32", "R_X86_64_GOTTPOFF", "R_X86_64_TPOFF32",
    "R_X86_64_PC64", "R_X86_64_GOTOFF64", "R_X86_64_GOTPC32", "R_X86_64_GOT64",
    "R_X86_64_GOTPCREL64", "R_X86_64_GOTPC64", "R_X86_64_GOTPLT64", "R_X86_64_PLTOFF64",
    "R_X86_64_SIZE32", "R_X86_64_SIZE64", "R_X86_64_GOTPC32_TLSDESC",
    "R_X86_64_TLSDESC_CALL", "R_X86_64_TLSDESC", "R_X86_64_IRELATIVE",
    "R_X86_64_RELATIVE64", "type 39", "type 40", "R_X86_64_GOTPCRELX",
    "R_X86_64_REX_GOTPCRELX"
};

static void type_name(uint32_t type, char *buf, size_t size)
{
    if (type < sizeof type_names / sizeof type_names[0])
        (void)snprintf(buf, size, "%s", type_names[type]);
    else
        (void)snprintf(buf, size, "type %u", (unsigned)type);
}

static int rel_error(struct ld *ld, struct ld_obj *o, unsigned sec,
                     const struct eobj_rela *r, const char *what)
{
    char tn[40];
    const char *sym = r->sym < o->e.nsym ? o->e.sym[r->sym].name : "";

    if (sym[0] == '\0' && r->sym < o->e.nsym && o->e.sym[r->sym].type == STT_SECTION &&
        o->e.sym[r->sym].shndx < o->e.shnum)
        sym = eobj_secname(&o->e, o->e.sym[r->sym].shndx);
    type_name(r->type, tn, sizeof tn);
    tool_error(ld->t, "%s: section %s, offset 0x%llx: %s against %s: %s", ld_where(o),
               eobj_secname(&o->e, sec), (unsigned long long)r->offset, tn,
               sym[0] != '\0' ? sym : "(unnamed)", what);
    return 0;
}

static int apply(struct ld *ld, struct ld_obj *o, unsigned sec, const struct eobj_rela *r,
                 unsigned char *image)
{
    const struct eobj_sec *s = &o->e.sec[sec];
    uint64_t size = r->type == R_X86_64_64 ? 8 : 4, sval, p, v;
    unsigned char *field;

    switch (r->type) {
    case R_X86_64_64:
    case R_X86_64_PC32:
    case R_X86_64_PLT32:
    case R_X86_64_32:
    case R_X86_64_32S:
        break;
    default:
        return rel_error(ld, o, sec, r, "relocation type not supported");
    }
    if (r->sym == 0 || r->sym >= o->e.nsym)
        return rel_error(ld, o, sec, r, "invalid symbol index");
    if (r->offset > s->size || size > s->size - r->offset)
        return rel_error(ld, o, sec, r, "field outside the section");
    if (!ld_symbol_value(ld, o, r->sym, &sval))
        return 0;
    p = o->sec[sec].addr + r->offset;
    v = sval + (uint64_t)r->addend; /* modulo 2^64 */
    field = image + (p - LD_BASE);
    switch (r->type) {
    case R_X86_64_64:
        elf_wr64(field, v);
        return 1;
    case R_X86_64_32:
        if (!fits_u32(v))
            return rel_error(ld, o, sec, r, "value does not fit in 32 bits (unsigned)");
        break;
    case R_X86_64_32S:
        if (!fits_s32(v))
            return rel_error(ld, o, sec, r, "value does not fit in 32 bits (signed)");
        break;
    default: /* PC32, PLT32 */
        v -= p;
        if (!fits_s32(v))
            return rel_error(ld, o, sec, r, "PC-relative value does not fit in 32 bits");
        break;
    }
    elf_wr32(field, (uint32_t)(v & 0xffffffffu));
    return 1;
}

int ld_relocate(struct ld *ld, unsigned char *image)
{
    size_t i;
    unsigned j;

    for (i = 0; i < ld->nobj && !ld->t->fatal; i++) {
        struct ld_obj *o = ld->obj[i];

        for (j = 1; j < o->e.shnum && !ld->t->fatal; j++) {
            unsigned r = o->sec[j].rela;
            size_t k, n;

            if (r == 0)
                continue;
            n = (size_t)(o->e.sec[r].size / ELF_RELA_SIZE);
            for (k = 0; k < n && !ld->t->fatal; k++) {
                struct eobj_rela rel;

                eobj_rela(&o->e, r, k, &rel);
                (void)apply(ld, o, j, &rel, image);
            }
        }
    }
    return ld->t->errors == 0;
}
