/*
 * slopas: symbols, sections and the emission of bytes, fixups and variable items into
 * the current section.
 *
 * Symbols are created on first mention -- a reference, a definition or a directive --
 * and get their place in the symbol table from that order, as GNU as orders them. A .L
 * symbol or numeric label gets its place later (as_sym_place): from the first directive
 * that names it, the first .set with it on either side, or else the first relocation
 * that names it.
 * Every section has a section symbol, created with the section; it is written only if
 * a relocation refers to it.
 */

#include <string.h>

#include "as.h"
#include "aself.h"

struct as_sec *as_sec(const struct as *as, uint32_t i)
{
    return *(struct as_sec **)as_vec_at(&as->secs, i);
}

static size_t hash(const char *s, size_t len)
{
    size_t h = 2166136261u;

    while (len--)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}

static struct as_sym *new_sym(struct as *as, const char *name, size_t len)
{
    struct as_sym *sym, **slot;

    if (as->nsyms >= AS_MAX_SYMBOLS) {
        as_error(as, "too many symbols (more than %u)", AS_MAX_SYMBOLS);
        as->stop = 1;
        return NULL;
    }
    sym = as_zalloc(as, sizeof *sym);
    if (sym == NULL)
        return NULL;
    sym->name = as_strndup(as, name, len);
    if (sym->name == NULL)
        return NULL;
    sym->len = len;
    sym->type = 0xff;
    sym->line = as->line;
    slot = as_vec_push(as, &as->syms);
    if (slot == NULL)
        return NULL;
    *slot = sym;
    as->nsyms++;
    return sym;
}

static int grow_table(struct as *as)
{
    size_t nsize = as->hsize ? as->hsize * 2u : 4096u, i;
    struct as_sym **nt = as_zalloc(as, nsize * sizeof *nt);

    if (nt == NULL)
        return -1;
    for (i = 0; i < as->hsize; i++) {
        struct as_sym *s = as->htab[i], *next;

        for (; s != NULL; s = next) {
            size_t h = hash(s->name, s->len) & (nsize - 1u);

            next = s->hnext;
            s->hnext = nt[h];
            nt[h] = s;
        }
    }
    as->htab = nt;
    as->hsize = nsize;
    return 0;
}

/* Gives a symbol the next place in the symbol table, unless it has one. */
int as_sym_place(struct as *as, struct as_sym *sym)
{
    struct as_sym **slot;

    if (sym->placed)
        return 0;
    slot = as_vec_push(as, &as->chain);
    if (slot == NULL)
        return -1;
    *slot = sym;
    sym->placed = 1;
    return 0;
}

struct as_sym *as_sym_lookup(struct as *as, const char *name, size_t len)
{
    struct as_sym *s;

    if (as->hsize == 0)
        return NULL;
    for (s = as->htab[hash(name, len) & (as->hsize - 1u)]; s != NULL; s = s->hnext) {
        if (s->len == len && memcmp(s->name, name, len) == 0)
            return s;
    }
    return NULL;
}

struct as_sym *as_sym_get(struct as *as, const char *name, size_t len)
{
    struct as_sym *s = as_sym_lookup(as, name, len);
    size_t h;

    if (s != NULL)
        return s;
    if (as->nsyms + 1u > as->hsize / 2u && grow_table(as) < 0)
        return NULL;
    s = new_sym(as, name, len);
    if (s == NULL)
        return NULL;
    s->temp = len >= 2 && name[0] == '.' && name[1] == 'L';
    if (!s->temp && as_sym_place(as, s) < 0)
        return NULL;
    h = hash(name, len) & (as->hsize - 1u);
    s->hnext = as->htab[h];
    as->htab[h] = s;
    return s;
}

/* Symbols outside the hash table, with the names GNU as writes when a relocation needs
 * them: a numeric local label N is .LN^BK for its K-th definition, the next one here. */
struct as_sym *as_sym_numeric(struct as *as, unsigned n)
{
    char name[24];
    uint32_t k = ++as->fb_count[n], digits = 1;
    size_t len = 0;
    struct as_sym *s;

    name[len++] = '.';
    name[len++] = 'L';
    if (n >= 10)
        name[len++] = (char)('0' + n / 10u);
    name[len++] = (char)('0' + n % 10u);
    name[len++] = '\002';
    while (k / digits >= 10)
        digits *= 10u;
    for (; digits > 0; digits /= 10u)
        name[len++] = (char)('0' + k / digits % 10u);
    s = new_sym(as, name, len);
    if (s == NULL)
        return NULL;
    s->len = 0;
    s->temp = 1;
    return s;
}

/* The current position, `.`: L0^A, with its place in the symbol table at once. */
struct as_sym *as_sym_dot(struct as *as)
{
    struct as_sym *s = new_sym(as, "L0\001", 3);

    if (s == NULL || as_sym_place(as, s) < 0)
        return NULL;
    s->len = 0;
    s->temp = 1;
    return s;
}

/* A label defined so far; a local common symbol becomes one only after the last line. */
int as_is_label(const struct as *as, const struct as_sym *sym)
{
    size_t i;

    for (i = 0; i < as->lcomms.count; i++) {
        if (((struct as_lcomm *)as_vec_at(&as->lcomms, i))->sym == sym)
            return 0;
    }
    return sym->kind == SK_LABEL;
}

int as_is_got(const struct as_sym *sym)
{
    return sym->len == 21 && memcmp(sym->name, "_GLOBAL_OFFSET_TABLE_", 21) == 0;
}

/* The errors of every definition: a label, .set, .comm. GNU as treats the name
 * _GLOBAL_OFFSET_TABLE_ specially also where the file defines it. */
int as_check_defined(struct as *as, const struct as_sym *sym)
{
    if (sym->kind != SK_UNDEF) {
        as_error(as, "symbol %s is already defined", sym->name);
        return -1;
    }
    if (as_is_got(sym)) {
        as_error(as, "_GLOBAL_OFFSET_TABLE_ cannot be defined (not supported)");
        return -1;
    }
    return 0;
}

static int name_is(const char *name, size_t len, const char *what)
{
    return strlen(what) == len && memcmp(name, what, len) == 0;
}

static int name_prefix(const char *name, size_t len, const char *base)
{
    size_t n = strlen(base);

    return len == n ? memcmp(name, base, n) == 0
                    : len > n && memcmp(name, base, n) == 0 && name[n] == '.';
}

/* The attributes GNU as gives a section that is named without them. Only the names
 * the survey met (README §11); 0 if the name has no default. */
static int default_attrs(const char *name, size_t len, uint32_t *type, uint64_t *flags)
{
    *type = SHT_PROGBITS;
    if (name_prefix(name, len, ".text"))
        *flags = SHF_ALLOC | SHF_EXECINSTR;
    else if (name_prefix(name, len, ".data"))
        *flags = SHF_ALLOC | SHF_WRITE;
    else if (name_prefix(name, len, ".rodata"))
        *flags = SHF_ALLOC;
    else if (name_prefix(name, len, ".bss")) {
        *type = SHT_NOBITS;
        *flags = SHF_ALLOC | SHF_WRITE;
    } else if (name_is(name, len, ".note.GNU-stack"))
        *flags = 0;
    else
        return 0;
    return 1;
}

static int new_section(struct as *as, const char *name, size_t len, uint32_t type,
                       uint64_t flags, uint64_t entsize)
{
    struct as_sec *sec, **slot;

    if (as->secs.count >= AS_MAX_SECTIONS) {
        as_error(as, "too many sections (more than %u)", AS_MAX_SECTIONS);
        as->stop = 1;
        return -1;
    }
    sec = as_zalloc(as, sizeof *sec);
    if (sec == NULL)
        return -1;
    sec->name = as_strndup(as, name, len);
    if (sec->name == NULL)
        return -1;
    sec->type = type;
    sec->flags = flags;
    sec->entsize = entsize;
    sec->align = 1;
    as_vec_init(&sec->items, sizeof(struct as_item));
    as_vec_init(&sec->fixes, sizeof(struct as_fix));
    as_vec_init(&sec->relocs, sizeof(struct as_reloc));
    as_vec_init(&sec->data.chunks, sizeof(unsigned char *));
    sec->sym = new_sym(as, name, len);
    if (sec->sym == NULL)
        return -1;
    sec->sym->is_section = 1;
    sec->sym->kind = SK_LABEL;
    sec->sym->type = STT_SECTION;
    sec->sym->secidx = (uint32_t)as->secs.count;
    sec->sym->pos.sec = (uint32_t)as->secs.count;
    if (as_sym_place(as, sec->sym) < 0)
        return -1;
    slot = as_vec_push(as, &as->secs);
    if (slot == NULL)
        return -1;
    *slot = sec;
    as->cur = (uint32_t)(as->secs.count - 1u);
    return 0;
}

/* Switches to section NAME, creating it. With have_attrs, the attributes must equal
 * those of an existing section of that name. */
int as_section(struct as *as, const char *name, size_t len, int have_attrs, uint32_t type,
               uint64_t flags, uint64_t entsize)
{
    size_t h;

    /* open addressing; AS_MAX_SECTIONS keeps the table less than half full */
    if (as->sechash == NULL) {
        as->sechash = as_zalloc(as, AS_SEC_HASH * sizeof *as->sechash);
        if (as->sechash == NULL)
            return -1;
    }
    for (h = hash(name, len) & (AS_SEC_HASH - 1u); as->sechash[h] != 0;
         h = (h + 1u) & (AS_SEC_HASH - 1u)) {
        uint32_t i = as->sechash[h] - 1u;
        struct as_sec *sec = as_sec(as, i);

        if (strlen(sec->name) == len && memcmp(sec->name, name, len) == 0) {
            if (have_attrs && (sec->type != type || sec->flags != flags ||
                               sec->entsize != entsize)) {
                as_error(as, "section %s redeclared with different attributes", sec->name);
                return -1;
            }
            as->cur = i;
            return 0;
        }
    }
    if (!have_attrs) {
        entsize = 0;
        if (!default_attrs(name, len, &type, &flags)) {
            as_error(as, "section %.*s needs its flags and type (not supported: a "
                     "section name without defaults)", (int)len, name);
            return -1;
        }
    }
    if (new_section(as, name, len, type, flags, entsize) < 0)
        return -1;
    as->sechash[h] = (uint32_t)as->secs.count;
    return 0;
}

/* Checks that need every line. A section's name is not a symbol: GNU as would take it as
 * the section, slopas refuses it (D-142, the maintainer's review of 2026-12-13), at the
 * line where the name was first used or defined; a name that never names a section stays
 * an ordinary symbol. A symbol cannot be set to a common one (GNU as), used or not. */
int as_check_symbols(struct as *as)
{
    size_t i;
    int rc = 0;

    for (i = 0; i < as->syms.count; i++) {
        struct as_sym *s = *(struct as_sym **)as_vec_at(&as->syms, i);
        struct as_value r;
        size_t h;

        if (s->kind == SK_EQU && as_resolve_sym(as, s, &r, s->line) < 0)
            return -1;
        if (s->kind == SK_EQU && r.add != NULL && r.add->kind == SK_COMMON) {
            as_error_at(as, s->line, "symbol %s is equated to a symbol that is not a label "
                        "(not supported)", s->name);
            rc = -1;
        }
        if (s->is_section || s->len == 0 || as->sechash == NULL)
            continue;
        for (h = hash(s->name, s->len) & (AS_SEC_HASH - 1u); as->sechash[h] != 0;
             h = (h + 1u) & (AS_SEC_HASH - 1u)) {
            const struct as_sec *sec = as_sec(as, as->sechash[h] - 1u);

            if (strlen(sec->name) == s->len && memcmp(sec->name, s->name, s->len) == 0) {
                as_error_at(as, s->line, "section name %s used as a %s (not supported)",
                            s->name, s->kind == SK_LABEL ? "label" : "symbol");
                rc = -1;
                break;
            }
        }
    }
    return rc;
}

void as_here(struct as *as, struct as_pos *pos)
{
    struct as_sec *sec = as_sec(as, as->cur);

    pos->sec = as->cur;
    pos->fixed = sec->fixed;
    pos->nvar = (uint32_t)sec->items.count;
}

int as_define_label(struct as *as, struct as_sym *sym)
{
    if (as_check_defined(as, sym) < 0)
        return -1;
    sym->kind = SK_LABEL;
    sym->line = as->line;
    as_here(as, &sym->pos);
    return 0;
}

static int grow(struct as *as, struct as_sec *sec, uint64_t n)
{
    if (n > AS_MAX_SECTION_SIZE || sec->fixed > AS_MAX_SECTION_SIZE - n ||
        as->total_bytes > AS_MAX_SECTION_SIZE - n) {
        as_error(as, "section %s too large (more than %u bytes in all sections)",
                 sec->name, AS_MAX_SECTION_SIZE);
        as->stop = 1;
        return -1;
    }
    sec->fixed += n;
    as->total_bytes += n;
    return 0;
}

int as_emit(struct as *as, const void *bytes, size_t len, int is_data)
{
    struct as_sec *sec = as_sec(as, as->cur);

    if (sec->type == SHT_NOBITS) {
        size_t i;

        if (!is_data && len > 0) {
            as_error(as, "instruction in section %s, which has no contents", sec->name);
            return -1;
        }
        for (i = 0; i < len; i++) {
            if (((const unsigned char *)bytes)[i] != 0) {
                as_error(as, "non-zero data in section %s, which has no contents",
                         sec->name);
                return -1;
            }
        }
    } else if (as_bytes_append(as, &sec->data, bytes, len) < 0) {
        return -1;
    }
    if (grow(as, sec, len) < 0)
        return -1;
    /* GNU as: a data directive that writes no byte still counts as data for the NOP
     * padding of a following alignment */
    sec->last_data = (unsigned char)is_data;
    return 0;
}

int as_emit_zero(struct as *as, uint64_t count)
{
    static const unsigned char zeros[256];
    struct as_sec *sec = as_sec(as, as->cur);

    sec->last_data = 1; /* also for no byte, as as_emit */
    if (sec->type == SHT_NOBITS)
        return grow(as, sec, count);
    if (count > AS_MAX_SECTION_SIZE) {
        as_error(as, "section %s too large (more than %u bytes in all sections)",
                 sec->name, AS_MAX_SECTION_SIZE);
        as->stop = 1;
        return -1;
    }
    while (count > 0) {
        size_t n = count > sizeof zeros ? sizeof zeros : (size_t)count;

        if (as_emit(as, zeros, n, 1) < 0)
            return -1;
        count -= n;
    }
    return 0;
}

/* A field at fixed offset `at` of the current section. */
int as_add_fix(struct as *as, size_t at, int size, int kind, int64_t pcadj,
               const struct as_value *val)
{
    struct as_sec *sec = as_sec(as, as->cur);
    struct as_fix *fix = as_vec_push(as, &sec->fixes);

    if (fix == NULL)
        return -1;
    fix->pos.sec = as->cur;
    fix->pos.fixed = at;
    fix->pos.nvar = (uint32_t)sec->items.count;
    fix->size = (unsigned char)size;
    fix->kind = (unsigned char)kind;
    fix->pcadj = pcadj;
    fix->val = *val;
    fix->line = as->line;
    return 0;
}

struct as_item *as_add_item(struct as *as, int kind)
{
    struct as_sec *sec = as_sec(as, as->cur);
    struct as_item *it = as_vec_push(as, &sec->items);

    if (it == NULL)
        return NULL;
    it->fixed = sec->fixed;
    it->kind = (unsigned char)kind;
    it->line = as->line;
    return it;
}

/* Follows .set chains: the value SYM stands for, as a label, common or undefined
 * symbol plus a constant, or a constant (add == NULL). */
int as_resolve_sym(struct as *as, struct as_sym *sym, struct as_value *out, unsigned line)
{
    int depth = 0;
    int64_t c = 0;

    out->op = OP_NONE;
    while (sym->kind == SK_EQU) {
        if (++depth > AS_MAX_EQU_DEPTH) {
            as_error_at(as, line, "symbol %s is defined in terms of itself or through more "
                        "than %d .set symbols", sym->name, AS_MAX_EQU_DEPTH);
            return -1;
        }
        if (sym->equ.sub != NULL) {
            as_error_at(as, line, "symbol %s: a difference of symbols cannot be equated "
                        "(not supported)", sym->name);
            return -1;
        }
        c = (int64_t)((uint64_t)c + (uint64_t)sym->equ.c);
        if (sym->equ.add == NULL) {
            out->add = NULL;
            out->sub = NULL;
            out->c = c;
            return 0;
        }
        sym = sym->equ.add;
    }
    if (sym->kind == SK_ABS) {
        out->add = NULL;
        out->c = (int64_t)((uint64_t)c + (uint64_t)sym->absval);
    } else {
        out->add = sym;
        out->c = c;
    }
    out->sub = NULL;
    return 0;
}
