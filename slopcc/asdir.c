/*
 * slopas: directives. The supported set is the survey's (docs/slopcc/README.md §10):
 * sections (.text .data .bss .section), symbols (.globl .global .weak .local .hidden
 * .protected .internal .type .size .comm .set .equ), data (.byte .value .short .word
 * .long .int .quad .zero .skip .space .fill .string .asciz .ascii .base64 .uleb128
 * .sleb128), alignment (.p2align .align .balign), .file and .ident. Every other
 * directive is refused by name.
 */

#include <string.h>

#include "as.h"
#include "aself.h"

static int end_of_args(struct as *as, const char *p)
{
    p = as_skip_space(p);
    if (*p != '\0') {
        as_error(as, "unexpected text: %s", p);
        return -1;
    }
    return 0;
}

static const char *comma(const char *p)
{
    p = as_skip_space(p);
    return *p == ',' ? as_skip_space(p + 1) : NULL;
}

static int const_expr(struct as *as, const char **p, int64_t *out, const char *what)
{
    struct as_value v;

    if (as_parse_expr(as, p, &v) < 0)
        return -1;
    if (!as_value_const(&v)) {
        as_error(as, "%s must be a constant", what);
        return -1;
    }
    *out = v.c;
    return 0;
}

static int symbol_name(struct as *as, const char **p, struct as_sym **out)
{
    const char *s = as_skip_space(*p), *e = s;

    if (!as_is_symstart((unsigned char)*s)) {
        as_error(as, "expected a symbol name");
        return -1;
    }
    while (as_is_symchar((unsigned char)*e))
        e++;
    *out = as_sym_get(as, s, (size_t)(e - s));
    if (*out == NULL)
        return -1;
    *p = e;
    return 0;
}

/* String literal with GNU as escapes: \b \f \n \r \t \\ \" \' octal \NNN (at most
 * 3 digits, value up to 255) and \xH or \xHH. */
int as_parse_string(struct as *as, const char **pp, struct as_bytes *out)
{
    const char *p = as_skip_space(*pp);

    if (*p != '"') {
        as_error(as, "expected a string literal");
        return -1;
    }
    p++;
    while (*p != '"') {
        unsigned char c = (unsigned char)*p++;

        if (c == '\0') {
            as_error(as, "unterminated string literal");
            return -1;
        }
        if (c == '\\') {
            unsigned v;
            int n;

            c = (unsigned char)*p++;
            switch (c) {
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case '\\': case '"': case '\'': break;
            case 'x':
                v = 0;
                for (n = 0; n < 3; n++) {
                    char h = *p;
                    unsigned d;

                    if (h >= '0' && h <= '9')
                        d = (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f')
                        d = (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F')
                        d = (unsigned)(h - 'A' + 10);
                    else
                        break;
                    if (n == 2) {
                        as_error(as, "\\x escape with more than two hexadecimal digits "
                                 "(not supported)");
                        return -1;
                    }
                    v = v * 16u + d;
                    p++;
                }
                if (n == 0) {
                    as_error(as, "\\x escape without hexadecimal digits");
                    return -1;
                }
                c = (unsigned char)v;
                break;
            default:
                if (c >= '0' && c <= '7') {
                    v = (unsigned)(c - '0');
                    for (n = 1; n < 3 && *p >= '0' && *p <= '7'; n++)
                        v = v * 8u + (unsigned)(*p++ - '0');
                    if (v > 255) {
                        as_error(as, "octal escape \\%o is larger than a byte", v);
                        return -1;
                    }
                    c = (unsigned char)v;
                    break;
                }
                if (c == '\0') {
                    as_error(as, "unterminated string literal");
                    return -1;
                }
                as_error(as, "unknown escape sequence \\%c in a string", c);
                return -1;
            }
        }
        if (as_bytes_append(as, out, &c, 1) < 0)
            return -1;
    }
    *pp = p + 1;
    return 0;
}

static int emit_bytes(struct as *as, const struct as_bytes *b)
{
    size_t i = 0;
    uint64_t left = b->len;

    while (left > 0) {
        unsigned char **chunk = as_vec_at(&b->chunks, i++);
        size_t n = left > AS_CHUNK ? AS_CHUNK : (size_t)left;

        if (as_emit(as, *chunk, n, 1) < 0)
            return -1;
        left -= n;
    }
    return 0;
}

static int strings(struct as *as, const char *p, int nul)
{
    for (;;) {
        struct as_bytes b;

        memset(&b, 0, sizeof b);
        if (as_parse_string(as, &p, &b) < 0)
            return -1;
        if (nul && as_bytes_append(as, &b, "", 1) < 0)
            return -1;
        if (emit_bytes(as, &b) < 0)
            return -1;
        p = as_skip_space(p);
        if (*p != ',')
            return end_of_args(as, p);
        p++;
    }
}

static int b64digit(char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

/* .base64 "..." (RFC 4648 alphabet, '=' padding at the end only). */
static int base64(struct as *as, const char *p)
{
    p = as_skip_space(p);
    if (*p != '"') {
        as_error(as, "expected a string literal");
        return -1;
    }
    p++;
    for (;;) {
        int d[4], i, pad = 0;
        unsigned char out[3];

        if (*p == '"')
            break;
        for (i = 0; i < 4; i++) {
            if (p[i] == '=' && i >= 2) {
                pad++;
                d[i] = 0;
                continue;
            }
            d[i] = pad ? -1 : b64digit(p[i]);
            if (d[i] < 0) {
                as_error(as, "invalid base64 data");
                return -1;
            }
        }
        p += 4;
        if (pad && *p != '"') {
            as_error(as, "invalid base64 data: padding before the end");
            return -1;
        }
        if (pad == 1 && (d[2] & 3)) {
            as_error(as, "invalid base64 data: non-zero bits in the padding");
            return -1;
        }
        if (pad == 2 && (d[1] & 15)) {
            as_error(as, "invalid base64 data: non-zero bits in the padding");
            return -1;
        }
        out[0] = (unsigned char)(d[0] << 2 | d[1] >> 4);
        out[1] = (unsigned char)((d[1] & 15) << 4 | d[2] >> 2);
        out[2] = (unsigned char)((d[2] & 3) << 6 | d[3]);
        if (as_emit(as, out, (size_t)(3 - pad), 1) < 0)
            return -1;
    }
    return end_of_args(as, p + 1);
}

static int range_ok(int64_t v, int size)
{
    if (size == 8)
        return 1;
    return v >= -((int64_t)1 << (size * 8 - 1)) && v < ((int64_t)1 << (size * 8));
}

/* .byte .value .long .quad: constants, or symbols that become fixups. */
static int data(struct as *as, const char *p, int size)
{
    for (;;) {
        struct as_value v;
        unsigned char buf[8];
        uint64_t u;
        int i;

        if (as_parse_expr(as, &p, &v) < 0)
            return -1;
        if (as_value_const(&v)) {
            if (!range_ok(v.c, size)) {
                as_error(as, "value %lld does not fit in %d byte%s", (long long)v.c, size,
                         size > 1 ? "s" : "");
                return -1;
            }
        } else {
            struct as_sec *sec = as_sec(as, as->cur);

            if (sec->type == ELF_SHT_NOBITS) {
                as_error(as, "symbol value in section %s, which has no contents",
                         sec->name);
                return -1;
            }
            if (as_add_fix(as, (size_t)sec->fixed, size, FK_DATA, 0, &v) < 0)
                return -1;
            v.c = 0;
        }
        u = (uint64_t)v.c;
        for (i = 0; i < size; i++)
            buf[i] = (unsigned char)(u >> (8 * i));
        if (as_emit(as, buf, (size_t)size, 1) < 0)
            return -1;
        p = as_skip_space(p);
        if (*p != ',')
            return end_of_args(as, p);
        p++;
    }
}

static int leb128(struct as *as, const char *p, int is_signed)
{
    for (;;) {
        int64_t v;
        unsigned char buf[10];
        size_t n = 0;

        if (const_expr(as, &p, &v, is_signed ? ".sleb128 value" : ".uleb128 value") < 0)
            return -1;
        if (is_signed) {
            for (;;) {
                unsigned char b = (unsigned char)(v & 0x7f);
                int64_t rest = v < 0 ? ~(~v >> 7) : v >> 7;

                if ((rest == 0 && !(b & 0x40)) || (rest == -1 && (b & 0x40))) {
                    buf[n++] = b;
                    break;
                }
                buf[n++] = (unsigned char)(b | 0x80);
                v = rest;
            }
        } else {
            uint64_t u = (uint64_t)v;

            do {
                unsigned char b = (unsigned char)(u & 0x7f);

                u >>= 7;
                buf[n++] = (unsigned char)(u ? b | 0x80 : b);
            } while (u);
        }
        if (as_emit(as, buf, n, 1) < 0)
            return -1;
        p = as_skip_space(p);
        if (*p != ',')
            return end_of_args(as, p);
        p++;
    }
}

/* .zero N, .skip N[, FILL], .space N[, FILL] */
static int skip(struct as *as, const char *p, int fill_allowed)
{
    int64_t n, fill = 0;
    const char *q;

    if (const_expr(as, &p, &n, "the size") < 0)
        return -1;
    if (n < 0) {
        as_error(as, "negative size %lld", (long long)n);
        return -1;
    }
    q = comma(p);
    if (q != NULL && fill_allowed) {
        p = q;
        if (const_expr(as, &p, &fill, "the fill value") < 0)
            return -1;
        if (fill < -128 || fill > 255) {
            as_error(as, "fill value %lld does not fit in a byte", (long long)fill);
            return -1;
        }
    }
    if (end_of_args(as, p) < 0)
        return -1;
    if ((fill & 0xff) == 0)
        return as_emit_zero(as, (uint64_t)n);
    if ((uint64_t)n > AS_MAX_SECTION_SIZE) {
        as_error(as, "size %lld too large", (long long)n);
        return -1;
    }
    while (n-- > 0) {
        unsigned char b = (unsigned char)fill;

        if (as_emit(as, &b, 1, 1) < 0)
            return -1;
    }
    return 0;
}

/* .fill REPEAT[, SIZE[, VALUE]]: REPEAT copies of VALUE in SIZE bytes (at most 8). */
static int fill(struct as *as, const char *p)
{
    int64_t rep, size = 1, value = 0;
    const char *q;
    unsigned char buf[8];
    int i;

    if (const_expr(as, &p, &rep, "the repeat count") < 0)
        return -1;
    q = comma(p);
    if (q != NULL) {
        p = q;
        if (const_expr(as, &p, &size, "the size") < 0)
            return -1;
        q = comma(p);
        if (q != NULL) {
            p = q;
            if (const_expr(as, &p, &value, "the value") < 0)
                return -1;
        }
    }
    if (end_of_args(as, p) < 0)
        return -1;
    if (rep < 0 || size < 0 || size > 8) {
        as_error(as, ".fill needs a repeat count of at least 0 and a size from 0 to 8");
        return -1;
    }
    if ((uint64_t)rep > AS_MAX_SECTION_SIZE || (uint64_t)(rep * size) > AS_MAX_SECTION_SIZE) {
        as_error(as, ".fill of %lld bytes is too large", (long long)rep);
        return -1;
    }
    if (value == 0)
        return as_emit_zero(as, (uint64_t)(rep * size));
    /* GNU as: the value is 4 bytes; a larger size gets zeros after them */
    for (i = 0; i < 8; i++)
        buf[i] = i < 4 ? (unsigned char)((uint64_t)value >> (8 * i)) : 0u;
    while (rep-- > 0) {
        if (as_emit(as, buf, (size_t)size, 1) < 0)
            return -1;
    }
    return 0;
}

/* .p2align, .align and .balign (bytes = 1 << p2). */
static int align_to(struct as *as, unsigned p2, int64_t fill, int64_t max);

static int align(struct as *as, const char *p, int is_pow)
{
    int64_t a, fill = -1, max = 0;
    const char *q;
    unsigned p2 = 0;

    if (const_expr(as, &p, &a, "the alignment") < 0)
        return -1;
    q = comma(p);
    if (q != NULL) {
        p = q;
        if (*p != ',') {
            if (const_expr(as, &p, &fill, "the fill value") < 0)
                return -1;
            if (fill < -128 || fill > 255) {
                as_error(as, "fill value %lld does not fit in a byte", (long long)fill);
                return -1;
            }
        }
        q = comma(p);
        if (q != NULL) {
            p = q;
            if (const_expr(as, &p, &max, "the maximum to skip") < 0)
                return -1;
            if (max <= 0) {
                as_error(as, "the maximum to skip must be at least 1 (not supported: %lld)",
                         (long long)max);
                return -1;
            }
        }
    }
    if (end_of_args(as, p) < 0)
        return -1;
    if (is_pow) {
        if (a < 0 || a > AS_MAX_ALIGN) {
            as_error(as, "alignment 2**%lld out of range (0 to %d)", (long long)a, AS_MAX_ALIGN);
            return -1;
        }
        p2 = (unsigned)a;
    } else {
        if (a <= 0 || (a & (a - 1)) != 0) {
            as_error(as, "alignment %lld is not a power of 2", (long long)a);
            return -1;
        }
        while (((int64_t)1 << p2) < a)
            p2++;
        if (p2 > AS_MAX_ALIGN) {
            as_error(as, "alignment %lld out of range (at most %d)", (long long)a,
                     1 << AS_MAX_ALIGN);
            return -1;
        }
    }
    return align_to(as, p2, fill, max);
}

/* Aligns the current section to 2**p2; fill -1: the default (NOPs in code, else 0);
 * max 0: no limit. */
static int align_to(struct as *as, unsigned p2, int64_t fill, int64_t max)
{
    struct as_sec *sec = as_sec(as, as->cur);
    struct as_item *it;

    if (sec->align < ((uint64_t)1 << p2))
        sec->align = (uint64_t)1 << p2;
    if (p2 == 0)
        return 0;
    it = as_add_item(as, IT_ALIGN);
    if (it == NULL)
        return -1;
    it->p2 = (unsigned char)p2;
    it->max = (uint32_t)(max >= (int64_t)1 << p2 ? 0 : max);
    it->fill_nop = (sec->flags & ELF_SHF_EXECINSTR) && sec->type != ELF_SHT_NOBITS &&
                   (fill < 0 || (fill & 0xff) == 0x90);
    it->fill = (unsigned char)(fill < 0 ? 0 : fill);
    it->after_data = sec->last_data;
    if (sec->type == ELF_SHT_NOBITS && (fill & 0xff) != 0 && fill >= 0) {
        as_error(as, "non-zero fill in section %s, which has no contents", sec->name);
        return -1;
    }
    return 0;
}

static int section_name(struct as *as, const char **pp, const char **name, size_t *len)
{
    const char *p = as_skip_space(*pp), *e = p;

    while (as_is_symchar((unsigned char)*e) || *e == '-')
        e++;
    if (e == p) {
        as_error(as, "expected a section name");
        return -1;
    }
    *name = p;
    *len = (size_t)(e - p);
    *pp = e;
    return 0;
}

static int section(struct as *as, const char *p)
{
    const char *name, *q;
    size_t len;
    uint64_t flags = 0, entsize = 0;
    uint32_t type = ELF_SHT_PROGBITS;
    struct as_bytes fl;
    size_t i;

    if (section_name(as, &p, &name, &len) < 0)
        return -1;
    q = comma(p);
    if (q == NULL) {
        if (end_of_args(as, p) < 0)
            return -1;
        return as_section(as, name, len, 0, 0, 0, 0);
    }
    p = q;
    memset(&fl, 0, sizeof fl);
    if (as_parse_string(as, &p, &fl) < 0)
        return -1;
    for (i = 0; i < fl.len; i++) {
        unsigned char c = ((unsigned char **)as_vec_at(&fl.chunks, 0))[0][i];

        switch (c) {
        case 'a': flags |= ELF_SHF_ALLOC; break;
        case 'w': flags |= ELF_SHF_WRITE; break;
        case 'x': flags |= ELF_SHF_EXECINSTR; break;
        case 'M': flags |= ELF_SHF_MERGE; break;
        case 'S': flags |= ELF_SHF_STRINGS; break;
        default:
            as_error(as, "section flag '%c' is not supported", c);
            return -1;
        }
    }
    q = comma(p);
    if (q != NULL) {
        const char *t = q, *e;

        p = q;
        if (*t != '@' && *t != '%') {
            as_error(as, "expected a section type (@progbits, @nobits or @note)");
            return -1;
        }
        t++;
        for (e = t; as_is_symchar((unsigned char)*e); e++)
            ;
        if (e - t == 8 && memcmp(t, "progbits", 8) == 0)
            type = ELF_SHT_PROGBITS;
        else if (e - t == 6 && memcmp(t, "nobits", 6) == 0)
            type = ELF_SHT_NOBITS;
        else if (e - t == 4 && memcmp(t, "note", 4) == 0)
            type = ELF_SHT_NOTE;
        else {
            as_error(as, "section type %.*s is not supported", (int)(e - q), q);
            return -1;
        }
        p = e;
        q = comma(p);
        if (q != NULL) {
            int64_t es;

            p = q;
            if (const_expr(as, &p, &es, "the entry size") < 0)
                return -1;
            if (es <= 0 || es > 0x10000) {
                as_error(as, "entry size %lld out of range", (long long)es);
                return -1;
            }
            if (!(flags & ELF_SHF_MERGE)) {
                as_error(as, "an entry size needs the M flag (not supported otherwise)");
                return -1;
            }
            entsize = (uint64_t)es;
        }
    }
    if (end_of_args(as, p) < 0)
        return -1;
    if ((flags & ELF_SHF_MERGE) && entsize == 0) {
        as_error(as, "the M flag needs an entry size");
        return -1;
    }
    if ((flags & ELF_SHF_STRINGS) && !(flags & ELF_SHF_MERGE)) {
        as_error(as, "the S flag without M is not supported");
        return -1;
    }
    return as_section(as, name, len, 1, type, flags, entsize);
}

static int symbol_list(struct as *as, const char *p, int bind, int vis)
{
    for (;;) {
        struct as_sym *sym;

        if (symbol_name(as, &p, &sym) < 0)
            return -1;
        if (bind != BIND_NONE) {
            if (sym->bind != BIND_NONE && sym->bind != bind) {
                as_error(as, "symbol %s: conflicting binding directives", sym->name);
                return -1;
            }
            if (bind == BIND_LOCAL && sym->kind == SK_COMMON) {
                as_error(as, "symbol %s: .local after .comm is not supported", sym->name);
                return -1;
            }
            sym->bind = (unsigned char)bind;
        } else {
            sym->vis = (unsigned char)vis;
        }
        p = as_skip_space(p);
        if (*p != ',')
            return end_of_args(as, p);
        p++;
    }
}

static int type_directive(struct as *as, const char *p)
{
    struct as_sym *sym;
    const char *t, *e;
    unsigned type;

    if (symbol_name(as, &p, &sym) < 0)
        return -1;
    t = comma(p);
    if (t == NULL || (*t != '@' && *t != '%')) {
        as_error(as, "expected , @function, @object or @notype");
        return -1;
    }
    t++;
    for (e = t; as_is_symchar((unsigned char)*e); e++)
        ;
    if (e - t == 8 && memcmp(t, "function", 8) == 0)
        type = ELF_STT_FUNC;
    else if (e - t == 6 && memcmp(t, "object", 6) == 0)
        type = ELF_STT_OBJECT;
    else if (e - t == 6 && memcmp(t, "notype", 6) == 0)
        type = ELF_STT_NOTYPE;
    else {
        as_error(as, "symbol type %.*s is not supported", (int)(e - t), t);
        return -1;
    }
    if (end_of_args(as, e) < 0)
        return -1;
    if (sym->type != 0xff && sym->type != type) {
        as_error(as, "symbol %s: conflicting .type", sym->name);
        return -1;
    }
    sym->type = (unsigned char)type;
    return 0;
}

static int size_directive(struct as *as, const char *p)
{
    struct as_sym *sym;
    const char *q;

    if (symbol_name(as, &p, &sym) < 0)
        return -1;
    q = comma(p);
    if (q == NULL) {
        as_error(as, "expected , and a size");
        return -1;
    }
    p = q;
    if (sym->has_size) {
        as_error(as, "symbol %s: second .size (not supported)", sym->name);
        return -1;
    }
    if (as_parse_expr(as, &p, &sym->size) < 0 || end_of_args(as, p) < 0)
        return -1;
    sym->has_size = 1;
    sym->size_line = as->line;
    return 0;
}

static int comm(struct as *as, const char *p)
{
    struct as_sym *sym;
    int64_t size, al;
    const char *q;

    if (symbol_name(as, &p, &sym) < 0)
        return -1;
    q = comma(p);
    if (q == NULL) {
        as_error(as, "expected , and a size");
        return -1;
    }
    p = q;
    if (const_expr(as, &p, &size, "the size") < 0)
        return -1;
    q = comma(p);
    if (q == NULL) {
        as_error(as, ".comm without an alignment is not supported");
        return -1;
    }
    p = q;
    if (const_expr(as, &p, &al, "the alignment") < 0 || end_of_args(as, p) < 0)
        return -1;
    if (size < 0 || (uint64_t)size > AS_MAX_SECTION_SIZE) {
        as_error(as, "common size %lld out of range", (long long)size);
        return -1;
    }
    if (al <= 0 || (al & (al - 1)) != 0 || al > (1 << AS_MAX_ALIGN)) {
        as_error(as, "common alignment %lld is not a power of 2 up to %d", (long long)al,
                 1 << AS_MAX_ALIGN);
        return -1;
    }
    if (sym->kind != SK_UNDEF) {
        as_error(as, "symbol %s is already defined", sym->name);
        return -1;
    }
    if (sym->bind == BIND_LOCAL) {
        /* A local common symbol is a label in .bss; GNU as allocates these after the
         * rest of .bss, in the order of their .comm (as_lcomm_finish). */
        struct as_lcomm *lc = as_vec_push(as, &as->lcomms);

        if (lc == NULL)
            return -1;
        lc->sym = sym;
        lc->size = (uint64_t)size;
        lc->p2 = 0;
        while (((int64_t)1 << lc->p2) < al)
            lc->p2++;
        sym->kind = SK_LABEL;
        sym->line = as->line;
        if (sym->type == 0xff)
            sym->type = ELF_STT_OBJECT;
        if (!sym->has_size) {
            sym->has_size = 1;
            sym->size.c = size;
        }
        return 0;
    }
    sym->kind = SK_COMMON;
    sym->line = as->line;
    sym->csize = (uint64_t)size;
    sym->calign = (uint64_t)al;
    return 0;
}

/* Allocates the local common symbols at the end of .bss. */
int as_lcomm_finish(struct as *as)
{
    size_t i;

    for (i = 0; i < as->lcomms.count; i++) {
        struct as_lcomm *lc = as_vec_at(&as->lcomms, i);

        if (as_section(as, ".bss", 4, 0, 0, 0, 0) < 0 || align_to(as, lc->p2, -1, 0) < 0)
            return -1;
        as_here(as, &lc->sym->pos);
        if (as_emit_zero(as, lc->size) < 0)
            return -1;
    }
    return 0;
}

static int file_directive(struct as *as, const char *p)
{
    struct as_bytes b;
    char *name;

    p = as_skip_space(p);
    if (*p != '"') {
        as_error(as, ".file with a file number (debug information) is not supported");
        return -1;
    }
    memset(&b, 0, sizeof b);
    if (as_parse_string(as, &p, &b) < 0 || end_of_args(as, p) < 0)
        return -1;
    if (as->file_name != NULL) {
        as_error(as, "second .file directive (not supported)");
        return -1;
    }
    name = as_alloc(as, (size_t)b.len + 1);
    if (name == NULL)
        return -1;
    if (b.len)
        as_bytes_copy(&b, (unsigned char *)name);
    name[b.len] = '\0';
    if (memchr(name, '\0', (size_t)b.len) != NULL) {
        as_error(as, ".file name contains a NUL byte");
        return -1;
    }
    as->file_name = name;
    return 0;
}

static int ident(struct as *as, const char *p)
{
    struct as_bytes b;
    uint32_t saved = as->cur;
    int rc;

    memset(&b, 0, sizeof b);
    if (as_parse_string(as, &p, &b) < 0 || end_of_args(as, p) < 0)
        return -1;
    if (as->comment_sec == 0) {
        if (as_section(as, ".comment", 8, 1, ELF_SHT_PROGBITS,
                       ELF_SHF_MERGE | ELF_SHF_STRINGS, 1) < 0)
            return -1;
        as->comment_sec = as->cur + 1u;
        if (as_emit(as, "", 1, 1) < 0)
            return -1;
    }
    as->cur = as->comment_sec - 1u;
    rc = as_bytes_append(as, &b, "", 1) < 0 ? -1 : emit_bytes(as, &b);
    as->cur = saved;
    return rc;
}

static int is(const char *name, size_t len, const char *what)
{
    return strlen(what) == len && memcmp(name, what, len) == 0;
}

int as_directive(struct as *as, const char *name, size_t len, const char *args)
{
    if (is(name, len, ".text") || is(name, len, ".data") || is(name, len, ".bss")) {
        if (*args != '\0') {
            as_error(as, "subsections are not supported");
            return -1;
        }
        return as_section(as, name, len, 0, 0, 0, 0);
    }
    if (is(name, len, ".section"))
        return section(as, args);
    if (is(name, len, ".globl") || is(name, len, ".global"))
        return symbol_list(as, args, BIND_GLOBAL, 0);
    if (is(name, len, ".weak"))
        return symbol_list(as, args, BIND_WEAK, 0);
    if (is(name, len, ".local"))
        return symbol_list(as, args, BIND_LOCAL, 0);
    if (is(name, len, ".hidden"))
        return symbol_list(as, args, BIND_NONE, ELF_STV_HIDDEN);
    if (is(name, len, ".protected"))
        return symbol_list(as, args, BIND_NONE, ELF_STV_PROTECTED);
    if (is(name, len, ".internal"))
        return symbol_list(as, args, BIND_NONE, ELF_STV_INTERNAL);
    if (is(name, len, ".type"))
        return type_directive(as, args);
    if (is(name, len, ".size"))
        return size_directive(as, args);
    if (is(name, len, ".comm"))
        return comm(as, args);
    if (is(name, len, ".set") || is(name, len, ".equ")) {
        struct as_sym *sym;
        const char *p = args, *q;

        if (symbol_name(as, &p, &sym) < 0)
            return -1;
        q = comma(p);
        if (q == NULL) {
            as_error(as, "expected , and an expression");
            return -1;
        }
        return as_set_symbol(as, sym, q);
    }
    if (is(name, len, ".byte"))
        return data(as, args, 1);
    if (is(name, len, ".value") || is(name, len, ".short") || is(name, len, ".word"))
        return data(as, args, 2);
    if (is(name, len, ".long") || is(name, len, ".int"))
        return data(as, args, 4);
    if (is(name, len, ".quad"))
        return data(as, args, 8);
    if (is(name, len, ".zero"))
        return skip(as, args, 0);
    if (is(name, len, ".skip") || is(name, len, ".space"))
        return skip(as, args, 1);
    if (is(name, len, ".fill"))
        return fill(as, args);
    if (is(name, len, ".string") || is(name, len, ".asciz"))
        return strings(as, args, 1);
    if (is(name, len, ".ascii"))
        return strings(as, args, 0);
    if (is(name, len, ".base64"))
        return base64(as, args);
    if (is(name, len, ".uleb128"))
        return leb128(as, args, 0);
    if (is(name, len, ".sleb128"))
        return leb128(as, args, 1);
    if (is(name, len, ".p2align"))
        return align(as, args, 1);
    if (is(name, len, ".align") || is(name, len, ".balign"))
        return align(as, args, 0);
    if (is(name, len, ".file"))
        return file_directive(as, args);
    if (is(name, len, ".ident"))
        return ident(as, args);
    as_error(as, "directive %.*s is not supported", (int)len, name);
    return -1;
}
