/*
 * slopld inputs (ld.h): objects and archives, and what slopld supports in them.
 *
 * Supported is what the project's C builds use (docs/slopcc/README.md §12, "Survey"),
 * completely; anything else is refused with a diagnostic naming the file, the section
 * or symbol and the feature, never linked in some approximate way:
 *
 *   .text, .text.*      SHT_PROGBITS, flags exactly alloc+exec        -> .text
 *   .rodata, .rodata.*  SHT_PROGBITS, alloc (+merge, +strings)        -> .rodata
 *   .data, .data.*      SHT_PROGBITS, flags exactly alloc+write       -> .data
 *   .bss, .bss.*        SHT_NOBITS, flags exactly alloc+write         -> .bss
 *   .tdata, .tdata.*    SHT_PROGBITS, flags exactly alloc+write+tls   -> .tdata
 *   .tbss, .tbss.*      SHT_NOBITS, flags exactly alloc+write+tls     -> .tbss
 *   .comment, .note.gnu.property   dropped (listed in the map)
 *   .note.GNU-stack     the non-executable-stack marker; with the exec flag refused
 *   symbol, string and SHT_RELA tables
 *
 * Mergeable sections are not merged: their contents are copied like any other.
 */

#include <string.h>

#include "elf.h"
#include "ld.h"

const char *ld_where(const struct ld_obj *o)
{
    return o->e.where;
}

/* 1 if `name` is `base` or starts with `base` followed by a dot. */
static int named(const char *name, const char *base)
{
    size_t n = strlen(base);

    return strncmp(name, base, n) == 0 && (name[n] == '\0' || name[n] == '.');
}

static int sec_error(struct ld *ld, struct ld_obj *o, unsigned i, const char *what)
{
    tool_error(ld->t, "%s: section %s: %s", ld_where(o), eobj_secname(&o->e, i), what);
    return 0;
}

static int classify_alloc(struct ld *ld, struct ld_obj *o, unsigned i)
{
    const struct eobj_sec *s = &o->e.sec[i];
    struct ld_sec *ls = &o->sec[i];
    uint64_t f = s->flags;

    ls->kind = SK_ALLOC;
    if (named(s->name, ".tdata")) {
        if (s->type != SHT_PROGBITS || f != (SHF_ALLOC | SHF_WRITE | SHF_TLS))
            return sec_error(ld, o, i, "a .tdata section must be SHT_PROGBITS with exactly "
                             "the flags alloc+write+tls");
        ls->out = OUT_TDATA;
        return 1;
    }
    if (named(s->name, ".tbss")) {
        if (s->type != SHT_NOBITS || f != (SHF_ALLOC | SHF_WRITE | SHF_TLS))
            return sec_error(ld, o, i, "a .tbss section must be SHT_NOBITS with exactly "
                             "the flags alloc+write+tls");
        ls->out = OUT_TBSS;
        return 1;
    }
    if ((f & SHF_TLS) != 0)
        return sec_error(ld, o, i, "only .tdata, .tbss and their .NAME.* forms may be "
                         "thread-local");
    if (s->type == SHT_NOBITS) {
        if (named(s->name, ".bss") && f == (SHF_ALLOC | SHF_WRITE)) {
            ls->out = OUT_BSS;
            return 1;
        }
        return sec_error(ld, o, i, "only .bss and .bss.* may be SHT_NOBITS, with flags "
                         "alloc+write");
    }
    if (named(s->name, ".text")) {
        if (f != (SHF_ALLOC | SHF_EXECINSTR))
            return sec_error(ld, o, i, "a .text section must have exactly the flags "
                             "alloc+exec");
        ls->out = OUT_TEXT;
        return 1;
    }
    if (named(s->name, ".rodata")) {
        if (f != SHF_ALLOC && f != (SHF_ALLOC | SHF_MERGE) &&
            f != (SHF_ALLOC | SHF_MERGE | SHF_STRINGS))
            return sec_error(ld, o, i, "a .rodata section must have the flags alloc, "
                             "alloc+merge or alloc+merge+strings");
        ls->out = OUT_RODATA;
        return 1;
    }
    if (named(s->name, ".data")) {
        if (f != (SHF_ALLOC | SHF_WRITE))
            return sec_error(ld, o, i, "a .data section must have exactly the flags "
                             "alloc+write");
        ls->out = OUT_DATA;
        return 1;
    }
    if ((f & SHF_WRITE) != 0 && (f & SHF_EXECINSTR) != 0)
        return sec_error(ld, o, i, "writable and executable sections are not supported");
    if (named(s->name, ".init") || named(s->name, ".fini") || named(s->name, ".ctors") ||
        named(s->name, ".dtors"))
        return sec_error(ld, o, i, "constructors and destructors are not supported");
    if (named(s->name, ".eh_frame") || named(s->name, ".gcc_except_table"))
        return sec_error(ld, o, i, "unwind tables are not supported");
    return sec_error(ld, o, i, "this allocated section is not supported (only .text, "
                     ".rodata, .data, .bss, .tdata, .tbss and their .NAME.* forms)");
}

static int classify(struct ld *ld, struct ld_obj *o)
{
    const uint64_t known = SHF_WRITE | SHF_ALLOC | SHF_EXECINSTR | SHF_MERGE |
                           SHF_STRINGS | SHF_INFO_LINK | SHF_TLS;
    unsigned i;

    for (i = 1; i < o->e.shnum; i++) {
        const struct eobj_sec *s = &o->e.sec[i];
        struct ld_sec *ls = &o->sec[i];

        ls->kind = SK_IGNORE;
        if ((s->flags & SHF_GROUP) != 0 || s->type == SHT_GROUP)
            return sec_error(ld, o, i, "section groups (COMDAT) are not supported");
        if ((s->flags & SHF_TLS) != 0 && ((s->flags & SHF_ALLOC) == 0 ||
                                          (s->type != SHT_PROGBITS && s->type != SHT_NOBITS)))
            return sec_error(ld, o, i, "the tls flag on a section that is not allocated data "
                             "is not supported");
        if ((s->flags & SHF_COMPRESSED) != 0)
            return sec_error(ld, o, i, "compressed sections are not supported");
        if ((s->flags & ~known) != 0) {
            tool_error(ld->t, "%s: section %s: flags 0x%llx are not supported", ld_where(o),
                       eobj_secname(&o->e, i), (unsigned long long)s->flags);
            return 0;
        }
        if ((s->flags & SHF_INFO_LINK) != 0 && s->type != SHT_RELA)
            return sec_error(ld, o, i, "the info-link flag outside a relocation section "
                             "is not supported");
        if (named(s->name, ".debug") || named(s->name, ".zdebug") ||
            strncmp(s->name, ".debug_", 7) == 0)
            return sec_error(ld, o, i, "debug sections are not supported");
        switch (s->type) {
        case SHT_SYMTAB:
        case SHT_STRTAB:
            if ((s->flags & SHF_ALLOC) != 0)
                return sec_error(ld, o, i, "an allocated symbol or string table is not "
                                 "supported");
            break;
        case SHT_RELA:
            if ((s->flags & SHF_ALLOC) != 0)
                return sec_error(ld, o, i, "an allocated relocation section is not "
                                 "supported");
            if (o->sec[s->info].rela != 0)
                return sec_error(ld, o, i, "a second relocation section for the same "
                                 "section");
            o->sec[s->info].rela = i;
            break;
        case SHT_PROGBITS:
        case SHT_NOBITS:
            if ((s->flags & SHF_ALLOC) != 0) {
                if (!classify_alloc(ld, o, i))
                    return 0;
            } else if (s->type == SHT_PROGBITS && strcmp(s->name, ".comment") == 0) {
                ls->kind = SK_DISCARD;
            } else if (s->type == SHT_PROGBITS && strcmp(s->name, ".note.GNU-stack") == 0) {
                if ((s->flags & SHF_EXECINSTR) != 0)
                    return sec_error(ld, o, i, "an executable stack is not supported");
                if (s->flags != 0) {
                    tool_error(ld->t, "%s: section %s: flags 0x%llx are not supported (only "
                               "none: a non-executable stack)", ld_where(o),
                               eobj_secname(&o->e, i), (unsigned long long)s->flags);
                    return 0;
                }
                ls->kind = SK_STACK;
            } else {
                return sec_error(ld, o, i, "this non-allocated section is not supported");
            }
            break;
        case SHT_NOTE:
            if (strcmp(s->name, ".note.gnu.property") != 0 || s->flags != SHF_ALLOC)
                return sec_error(ld, o, i, "notes other than .note.gnu.property are not "
                                 "supported");
            ls->kind = SK_DISCARD;
            break;
        case SHT_REL:
            return sec_error(ld, o, i, "SHT_REL relocations are not supported (only "
                             "SHT_RELA)");
        case SHT_INIT_ARRAY:
        case SHT_FINI_ARRAY:
        case SHT_PREINIT_ARRAY:
            return sec_error(ld, o, i, "constructors and destructors are not supported");
        case SHT_X86_64_UNWIND:
            return sec_error(ld, o, i, "unwind tables are not supported");
        default:
            tool_error(ld->t, "%s: section %s: section type 0x%x is not supported",
                       ld_where(o), eobj_secname(&o->e, i), (unsigned)s->type);
            return 0;
        }
    }
    for (i = 1; i < o->e.shnum; i++) {
        unsigned r = o->sec[i].rela;

        if (r == 0)
            continue;
        if (o->sec[i].kind != SK_ALLOC)
            return sec_error(ld, o, r, "relocations for a section that slopld does not "
                             "keep");
        if (o->sec[i].out == OUT_BSS || o->sec[i].out == OUT_TBSS)
            return sec_error(ld, o, r, "relocations for a SHT_NOBITS section");
    }
    return 1;
}

static int sym_error(struct ld *ld, struct ld_obj *o, const struct eobj_sym *s,
                     const char *what)
{
    tool_error(ld->t, "%s: symbol %s: %s", ld_where(o), s->name[0] != '\0' ? s->name :
               "(unnamed)", what);
    return 0;
}

/* The symbol rules of ld.h: what each kind of symbol may be. */
static int check_symbols(struct ld *ld, struct ld_obj *o)
{
    size_t i;

    for (i = 1; i < o->e.nsym; i++) {
        const struct eobj_sym *s = &o->e.sym[i];
        int local = i < o->e.first_global;

        /* A symbol defined in a section is thread-local exactly when the section is (a
           section symbol apart); a thread-local one cannot be absolute or common. */
        if (s->type == STT_TLS && s->shndx >= SHN_LORESERVE)
            return sym_error(ld, o, s, "an absolute or common thread-local symbol is not "
                             "supported");
        if (s->shndx != SHN_UNDEF && s->shndx < SHN_LORESERVE && s->type != STT_SECTION &&
            (s->type == STT_TLS) != ((o->e.sec[s->shndx].flags & SHF_TLS) != 0))
            return sym_error(ld, o, s, s->type == STT_TLS ?
                             "a thread-local symbol in a section that is not thread-local" :
                             "a symbol of a thread-local section that is not thread-local");
        if (s->type == STT_GNU_IFUNC)
            return sym_error(ld, o, s, "indirect functions (STT_GNU_IFUNC) are not "
                             "supported");
        if (local) {
            if (s->type != STT_NOTYPE && s->type != STT_OBJECT && s->type != STT_FUNC &&
                s->type != STT_SECTION && s->type != STT_FILE && s->type != STT_TLS)
                return sym_error(ld, o, s, "unsupported symbol type");
            if (s->shndx == SHN_UNDEF)
                return sym_error(ld, o, s, "an undefined local symbol");
            if (s->shndx == SHN_COMMON)
                return sym_error(ld, o, s, "a local common symbol");
            if (s->type == STT_FILE && s->shndx != SHN_ABS)
                return sym_error(ld, o, s, "a file symbol that is not absolute");
        } else {
            if (s->bind != STB_GLOBAL && s->bind != STB_WEAK)
                return sym_error(ld, o, s, "unsupported symbol binding");
            if (s->type != STT_NOTYPE && s->type != STT_OBJECT && s->type != STT_FUNC &&
                s->type != STT_TLS)
                return sym_error(ld, o, s, "unsupported type for a global symbol");
            if (s->name[0] == '\0')
                return sym_error(ld, o, s, "a global symbol without a name");
            if (s->shndx == SHN_COMMON) {
                if (s->bind != STB_GLOBAL)
                    return sym_error(ld, o, s, "a weak common symbol");
                if (!is_pow2(s->value) || s->value > EOBJ_MAX_ALIGN)
                    return sym_error(ld, o, s, "invalid alignment of a common symbol");
                if (s->size > LD_ADDR_LIMIT)
                    return sym_error(ld, o, s, "common symbol too large");
                continue;
            }
            if (s->shndx != SHN_UNDEF && s->shndx != SHN_ABS &&
                o->sec[s->shndx].kind != SK_ALLOC)
                return sym_error(ld, o, s, "defined in a section that slopld does not keep");
        }
        if (s->shndx != SHN_UNDEF && s->shndx < SHN_LORESERVE &&
            o->sec[s->shndx].kind == SK_ALLOC && s->value > o->e.sec[s->shndx].size)
            return sym_error(ld, o, s, "value outside its section");
    }
    return 1;
}

static int add_object(struct ld *ld, size_t file_index, const char *member,
                      const char *where, const unsigned char *data, size_t size,
                      struct ld_obj **out)
{
    struct ld_obj *o;

    if (ld->nobj >= LD_MAX_OBJECTS) {
        tool_error(ld->t, "%s: more than %u objects", where, LD_MAX_OBJECTS);
        return 0;
    }
    o = tool_zalloc(ld->t, sizeof *o);
    if (o == NULL)
        return 0;
    o->file = ld->opt->inputs[file_index].path;
    o->member = member;
    o->file_index = file_index;
    if (!eobj_parse(ld->t, &o->e, where, data, size))
        return 0;
    o->sec = tool_array(ld->t, o->e.shnum, sizeof *o->sec);
    o->gsym = tool_array(ld->t, o->e.nsym == 0 ? 1 : o->e.nsym, sizeof *o->gsym);
    if (o->sec == NULL || o->gsym == NULL)
        return 0;
    if (!classify(ld, o) || !check_symbols(ld, o))
        return 0;
    if (ld->nobj == ld->objcap) {
        size_t cap = ld->objcap == 0 ? 64 : ld->objcap * 2;
        struct ld_obj **p = tool_array(ld->t, cap, sizeof *p);

        if (p == NULL)
            return 0;
        if (ld->nobj != 0)
            memcpy(p, ld->obj, ld->nobj * sizeof *p);
        ld->obj = p;
        ld->objcap = cap;
    }
    ld->obj[ld->nobj++] = o;
    if (out != NULL)
        *out = o;
    return ld_add_symbols(ld, o);
}

static int record_pull(struct ld *ld, struct ld_obj *member, struct ld_obj *by,
                       const char *sym)
{
    if (ld->npull == ld->pullcap) {
        size_t cap = ld->pullcap == 0 ? 64 : ld->pullcap * 2;
        struct ld_pull *p = tool_array(ld->t, cap, sizeof *p);

        if (p == NULL)
            return 0;
        if (ld->npull != 0)
            memcpy(p, ld->pull, ld->npull * sizeof *p);
        ld->pull = p;
        ld->pullcap = cap;
    }
    ld->pull[ld->npull].member = member;
    ld->pull[ld->npull].by = by;
    ld->pull[ld->npull].sym = sym;
    ld->npull++;
    return 1;
}

/* "ARCHIVE(MEMBER)", the name of a member in diagnostics and in the map. */
static char *member_where(struct ld *ld, const char *path, const char *member)
{
    size_t n1 = strlen(path), n2 = strlen(member), len;
    char *where;

    if (!size_add(n1, n2, &len) || !size_add(len, 3, &len))
        return NULL;
    where = tool_alloc(ld->t, len);
    if (where == NULL)
        return NULL;
    memcpy(where, path, n1);
    where[n1] = '(';
    memcpy(where + n1 + 1, member, n2);
    where[n1 + 1 + n2] = ')';
    where[n1 + 2 + n2] = '\0';
    return where;
}

/*
 * 1 if member `m` defines `name` with a definition that replaces a common symbol: a
 * global (not weak) symbol defined in a section or absolute. The member's symbol table
 * is read once (parsed[m]); a member that is not a valid object is an error here, as it
 * would be if it were linked. -1 after an error.
 */
static int defines_strongly(struct ld *ld, const char *path, const struct archive *a,
                            size_t m, struct eobj **parsed, const char *name)
{
    struct eobj *e = parsed[m];
    size_t i;

    if (e == NULL) {
        char *where = member_where(ld, path, a->member[m].name);

        e = tool_zalloc(ld->t, sizeof *e);
        if (where == NULL || e == NULL ||
            !eobj_parse(ld->t, e, where, a->member[m].data, a->member[m].size))
            return -1;
        parsed[m] = e;
    }
    for (i = e->first_global; i < e->nsym; i++) {
        const struct eobj_sym *s = &e->sym[i];

        if (s->bind == STB_GLOBAL && s->shndx != SHN_UNDEF && s->shndx != SHN_COMMON &&
            strcmp(s->name, name) == 0)
            return 1;
    }
    return 0;
}

/* 1 if `g` is wanted by the archive rule: undefined with a non-weak reference, or
   common. */
static int wanted(const struct ld_sym *g)
{
    return g != NULL && ((g->state == GS_UNDEF && g->strong_ref) || g->state == GS_COMMON);
}

/*
 * The archive rule (GNU ld's, as observed with GNU ld 2.47; docs/slopcc/README.md §12):
 * a member is linked when the symbol index says it defines a symbol that, at that
 * moment, is either undefined and referenced by a non-weak reference, or common while
 * the member defines it with a strong definition (in a section or absolute; a weak or
 * common definition does not link it). The index is scanned again only when linking a
 * member adds a new undefined or common symbol to the linker's symbol table (GNU ld's
 * undefs-list rule, ldsym.c): a common symbol that only replaces an existing weak
 * undefined reference does not cause another pass. A member linked late can need one
 * listed earlier; archives before this one are not scanned again (as GNU ld without
 * --start-group), so the order of the command line still matters. ldscan.c gives the
 * entries of these passes that can link a member, in the same order, so the work does
 * not grow with the passes.
 */
static int add_archive(struct ld *ld, size_t file_index)
{
    const struct ld_input_file *f = &ld->opt->inputs[file_index];
    struct archive a;
    struct ld_scan scan;
    unsigned char *linked;
    struct eobj **parsed;
    size_t k;

    if (!ar_parse(ld->t, &a, f->path, f->data, f->size))
        return 0;
    if (!a.has_index) {
        tool_error(ld->t, "%s: archive without a symbol index (create it with sloparc "
                   "rcs)", f->path);
        return 0;
    }
    linked = tool_zalloc(ld->t, a.nmember == 0 ? 1 : a.nmember);
    parsed = tool_array(ld->t, a.nmember == 0 ? 1 : a.nmember, sizeof *parsed);
    if (linked == NULL || parsed == NULL || !ld_scan_init(ld->t, &scan, &a))
        return 0;
    while (ld_scan_next(&scan, &k)) {
        size_t m = a.sym[k].member, i;
        struct ld_sym *g = ld_lookup(ld, a.sym[k].name, 0);
        struct ld_obj *o, *by;
        char *where;

        if (!wanted(g)) {
            ld_scan_keep(&scan);
            continue;
        }
        if (linked[m]) {
            ld_scan_forget(&scan);
            continue;
        }
        if (g->state == GS_UNDEF) {
            by = g->ref;
        } else {
            int d = defines_strongly(ld, f->path, &a, m, parsed, g->name);

            if (d < 0)
                return 0;
            if (d == 0) {
                ld_scan_forget(&scan);
                continue;
            }
            by = g->def;
        }
        ld_scan_forget(&scan);
        linked[m] = 1;
        where = member_where(ld, f->path, a.member[m].name);
        if (where == NULL)
            return 0;
        if (!add_object(ld, file_index, a.member[m].name, where, a.member[m].data,
                        a.member[m].size, &o))
            return 0;
        if (ld->undefs_grown)
            ld_scan_rescan(&scan);
        if (!record_pull(ld, o, by, g->name))
            return 0;
        if (ld->t->fatal)
            return 0;
        for (i = o->e.first_global; i < o->e.nsym; i++) {
            if (wanted(o->gsym[i]))
                ld_scan_wanted(&scan, o->gsym[i]->name, k);
        }
    }
    return 1;
}

int ld_add_file(struct ld *ld, size_t file_index)
{
    const struct ld_input_file *f = &ld->opt->inputs[file_index];

    if (ar_is_archive(f->data, f->size) ||
        (f->size >= AR_MAGIC_SIZE && memcmp(f->data, "!<thin>\n", AR_MAGIC_SIZE) == 0))
        return add_archive(ld, file_index);
    if (f->size >= 4 && memcmp(f->data, "\177ELF", 4) == 0)
        return add_object(ld, file_index, NULL, f->path, f->data, f->size, NULL);
    tool_error(ld->t, "%s: not an ELF object or an archive", f->path);
    return 0;
}
