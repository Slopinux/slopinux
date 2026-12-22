/*
 * slopas: directives. The supported set is the survey's (docs/slopcc/README.md §11):
 * sections (.text .data .bss .section .pushsection .popsection), symbols (.globl
 * .global .weak .local .hidden .protected .internal .type .size .comm .set .equ), data
 * (.byte .value .short .word .long .int .quad .zero .skip .space .fill .string .asciz
 * .ascii .base64 .uleb128 .sleb128), alignment (.p2align .align .balign), .file and
 * .ident. Every other directive is refused by name.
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
    if (*out == NULL || as_sym_place(as, *out) < 0)
        return -1;
    *p = e;
    return 0;
}

/* String literal with GNU as escapes: \b \f \n \r \t \\ \" \' octal \NNN (at most
 * 3 digits, value up to 255; a digit 8 or 9 among the three is refused) and \xH or
 * \xHH. */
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
                if (c >= '0' && c <= '9') {
                    /* GNU as takes up to three decimal digits as octal ones ("\18"
                     * is 0x10); slopas refuses a digit 8 or 9 among them */
                    const char *d = p - 1;

                    for (n = 1; n < 3 && d[n] >= '0' && d[n] <= '9'; n++)
                        ;
                    if (memchr(d, '8', (size_t)n) != NULL || memchr(d, '9', (size_t)n) != NULL) {
                        as_error(as, "octal escape \\%.*s has a digit 8 or 9 (GNU as reads it "
                                 "as an octal digit)", (int)n, d);
                        return -1;
                    }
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
    size_t i, n;

    if (b->len == 0)
        return as_emit(as, "", 0, 1); /* data for the padding rule (as_emit) */
    for (i = 0; i < b->chunks.count; i++) {
        const unsigned char *p = as_bytes_piece(b, i, &n);

        if (as_emit(as, p, n, 1) < 0)
            return -1;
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
            int kind = v.op == OP_DTPOFF && size == 8 ? FK_DTPOFF : FK_DATA;

            if (kind == FK_DATA && v.op == OP_DTPOFF) {
                as_error(as, "@dtpoff is only supported in .quad");
                return -1;
            }
            if (kind == FK_DATA && as_no_op(as, &v, "data") < 0)
                return -1;
            if (sec->type == SHT_NOBITS) {
                as_error(as, "symbol value in section %s, which has no contents",
                         sec->name);
                return -1;
            }
            if (as_add_fix(as, (size_t)sec->fixed, size, kind, 0, &v) < 0)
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
    if (n == 0)
        return as_emit(as, "", 0, 1); /* data for the padding rule (as_emit) */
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
    if (rep > 0 && value != 0) {
        /* GNU as writes the low bytes of the value, at most 4, and says nothing when
           more do not fit; slopas refuses the value (D-142 choice 4) */
        int w = size < 4 ? (int)size : 4;
        int fits = w == 0 ? 0
                   : value >= -((int64_t)1 << (8 * w - 1)) && value < ((int64_t)1 << (8 * w));

        if (!fits) {
            as_error(as, "fill value %lld does not fit in %d byte%s%s", (long long)value, w,
                     w == 1 ? "" : "s",
                     size > 4 ? " (.fill writes at most 4 bytes of the value)" : "");
            return -1;
        }
    }
    if (value == 0)
        return as_emit_zero(as, (uint64_t)(rep * size));
    /* GNU as: the value is 4 bytes; a larger size gets zeros after them */
    for (i = 0; i < 8; i++)
        buf[i] = i < 4 ? (unsigned char)((uint64_t)value >> (8 * i)) : 0u;
    if (rep == 0)
        return as_emit(as, buf, 0, 1); /* data for the padding rule (as_emit) */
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
    it->fill_nop = (sec->flags & SHF_EXECINSTR) && sec->type != SHT_NOBITS &&
                   (fill < 0 || (fill & 0xff) == 0x90);
    it->fill = (unsigned char)(fill < 0 ? 0 : fill);
    it->after_data = sec->last_data;
    if (sec->type == SHT_NOBITS && (fill & 0xff) != 0 && fill >= 0) {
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

/*
 * Section names GNU as 2.47 gives a type or flags of its own (found by experiment:
 * docs/slopcc/README.md §11). For the classes slopas models, explicit attributes are
 * accepted only in the forms GNU as keeps as written; the other names are refused, as
 * are debug sections and .eh_frame (D-142). Matching: N_EXACT the name itself, N_DOT the
 * name or the name followed by '.', N_ANY every name that starts with it.
 */
enum { N_EXACT, N_DOT, N_ANY };
enum {
    SC_REFUSE, SC_DEBUG, SC_UNWIND, SC_TEXT, SC_DATA, SC_RODATA, SC_BSS, SC_NOTE, SC_TDATA,
    SC_TBSS
};

static const struct {
    const char *name;
    unsigned char match, cls;
} special_sections[] = {
    { ".text", N_DOT, SC_TEXT }, { ".init", N_EXACT, SC_TEXT }, { ".fini", N_EXACT, SC_TEXT },
    { ".plt", N_EXACT, SC_TEXT },
    { ".data", N_DOT, SC_DATA }, { ".data1", N_EXACT, SC_DATA }, { ".got", N_EXACT, SC_DATA },
    { ".persistent", N_DOT, SC_DATA },
    { ".rodata", N_DOT, SC_RODATA }, { ".rodata1", N_EXACT, SC_RODATA },
    { ".bss", N_DOT, SC_BSS }, { ".noinit", N_DOT, SC_BSS }, { ".gnu.linkonce.b", N_DOT, SC_BSS },
    { ".gnu.linkonce.n", N_DOT, SC_BSS }, { ".gnu.linkonce.p", N_DOT, SC_DATA },
    { ".gnu.linkonce.lb", N_DOT, SC_REFUSE }, { ".gnu.linkonce.lr", N_DOT, SC_REFUSE },
    { ".gnu.linkonce.lt", N_DOT, SC_REFUSE },
    { ".note", N_ANY, SC_NOTE },
    { ".debug", N_ANY, SC_DEBUG }, { ".zdebug", N_ANY, SC_DEBUG },
    { ".eh_frame", N_ANY, SC_UNWIND },
    { ".init_array", N_DOT, SC_REFUSE }, { ".fini_array", N_DOT, SC_REFUSE },
    { ".preinit_array", N_DOT, SC_REFUSE }, { ".tdata", N_DOT, SC_TDATA },
    { ".tbss", N_DOT, SC_TBSS }, { ".ldata", N_DOT, SC_REFUSE }, { ".lbss", N_DOT, SC_REFUSE },
    { ".lrodata", N_DOT, SC_REFUSE }, { ".rel", N_ANY, SC_REFUSE },
    { ".gnu.lto_", N_ANY, SC_REFUSE }, { ".stab", N_ANY, SC_REFUSE },
    { ".dynamic", N_EXACT, SC_REFUSE }, { ".dynstr", N_EXACT, SC_REFUSE },
    { ".dynsym", N_EXACT, SC_REFUSE }, { ".hash", N_EXACT, SC_REFUSE },
    { ".gnu.hash", N_EXACT, SC_REFUSE }, { ".gnu.liblist", N_EXACT, SC_REFUSE },
    { ".gnu.conflict", N_EXACT, SC_REFUSE }, { ".gnu.version", N_EXACT, SC_REFUSE },
    { ".gnu.version_d", N_EXACT, SC_REFUSE }, { ".gnu.version_r", N_EXACT, SC_REFUSE },
    { ".symtab", N_EXACT, SC_REFUSE }, { ".strtab", N_EXACT, SC_REFUSE },
    { ".shstrtab", N_EXACT, SC_REFUSE }, { ".gnu_object_only", N_EXACT, SC_REFUSE },
};

/* The special_sections entry for a name, -1 for none; *suffixed: the name is longer. */
static int special_section(const char *name, size_t len, int *suffixed)
{
    size_t i;

    for (i = 0; i < sizeof special_sections / sizeof special_sections[0]; i++) {
        const char *b = special_sections[i].name;
        size_t n = strlen(b);

        if (len < n || memcmp(name, b, n) != 0)
            continue;
        *suffixed = len > n;
        if (len == n || special_sections[i].match == N_ANY ||
            (special_sections[i].match == N_DOT && name[n] == '.'))
            return (int)i;
    }
    return -1;
}

/* Refuses a section GNU as would give other attributes than slopas (see above).
 * `typed`: a type was written. */
static int check_special_section(struct as *as, const char *name, size_t len, int has_flags,
                                 int typed, uint32_t type, uint64_t flags)
{
    static const char *const forms[] = {
        [SC_TEXT] = "\"ax\" with @progbits or no type",
        [SC_DATA] = "\"aw\" with @progbits or no type",
        [SC_RODATA] = "\"a\" with @progbits or no type",
        [SC_BSS] = "\"aw\",@nobits",
        [SC_NOTE] = "\"\", \"a\" or \"x\" with a type",
        [SC_TDATA] = "\"awT\" with @progbits or no type",
        [SC_TBSS] = "\"awT\",@nobits",
    };
    uint64_t want = 0, base = flags & ~(uint64_t)(SHF_MERGE | SHF_STRINGS);
    int suffixed = 0, k = special_section(name, len, &suffixed), ok;

    if ((flags & SHF_TLS) &&
        (k < 0 || (special_sections[k].cls != SC_TDATA && special_sections[k].cls != SC_TBSS))) {
        as_error(as, "section %.*s: the T flag is only supported for .tdata and .tbss",
                 (int)len, name);
        return -1;
    }
    if (k < 0)
        return 0;
    switch (special_sections[k].cls) {
    case SC_REFUSE:
        as_error(as, "section %.*s is not supported (GNU as gives the name a type or "
                 "flags of its own)", (int)len, name);
        return -1;
    case SC_DEBUG:
        as_error(as, "section %.*s: debug information is not supported", (int)len, name);
        return -1;
    case SC_UNWIND:
        as_error(as, "section %.*s: unwind tables are not supported", (int)len, name);
        return -1;
    default:
        break;
    }
    if (!has_flags)
        return 0;
    switch (special_sections[k].cls) {
    case SC_TEXT: want = SHF_ALLOC | SHF_EXECINSTR; break;
    case SC_DATA: want = SHF_ALLOC | SHF_WRITE; break;
    case SC_RODATA: want = SHF_ALLOC; break;
    case SC_BSS: want = SHF_ALLOC | SHF_WRITE; break;
    case SC_TDATA:
    case SC_TBSS: want = SHF_ALLOC | SHF_WRITE | SHF_TLS; break;
    default: break;
    }
    if (special_sections[k].cls == SC_NOTE)
        ok = typed && (flags == 0 || flags == SHF_ALLOC || flags == SHF_EXECINSTR);
    else if (special_sections[k].cls == SC_BSS || special_sections[k].cls == SC_TBSS)
        ok = typed && type == SHT_NOBITS && flags == want;
    else if (special_sections[k].cls == SC_TDATA)
        ok = (!typed || type == SHT_PROGBITS) && flags == want;
    else
        ok = (!typed || type == SHT_PROGBITS) && base == want &&
             (base == flags || (suffixed && special_sections[k].match == N_DOT));
    if (!ok) {
        as_error(as, "section %.*s: these attributes are not supported for this name "
                 "(GNU as changes or warns about them; use %s)", (int)len, name,
                 forms[special_sections[k].cls]);
        return -1;
    }
    return 0;
}

static int section(struct as *as, const char *p)
{
    const char *name, *q;
    size_t len;
    uint64_t flags = 0, entsize = 0;
    uint32_t type = SHT_PROGBITS;
    struct as_bytes fl;
    size_t i;
    int typed = 0;

    if (section_name(as, &p, &name, &len) < 0)
        return -1;
    q = comma(p);
    if (q == NULL) {
        if (end_of_args(as, p) < 0 || check_special_section(as, name, len, 0, 0, 0, 0) < 0)
            return -1;
        return as_section(as, name, len, 0, 0, 0, 0);
    }
    p = q;
    memset(&fl, 0, sizeof fl);
    if (as_parse_string(as, &p, &fl) < 0)
        return -1;
    for (i = 0; i < fl.len; i++) {
        unsigned char c = as_bytes_at(&fl, i);

        switch (c) {
        case 'a': flags |= SHF_ALLOC; break;
        case 'w': flags |= SHF_WRITE; break;
        case 'x': flags |= SHF_EXECINSTR; break;
        case 'M': flags |= SHF_MERGE; break;
        case 'S': flags |= SHF_STRINGS; break;
        case 'T': flags |= SHF_TLS; break;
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
            type = SHT_PROGBITS;
        else if (e - t == 6 && memcmp(t, "nobits", 6) == 0)
            type = SHT_NOBITS;
        else if (e - t == 4 && memcmp(t, "note", 4) == 0)
            type = SHT_NOTE;
        else {
            as_error(as, "section type %.*s is not supported", (int)(e - q), q);
            return -1;
        }
        typed = 1;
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
            if (!(flags & SHF_MERGE)) {
                as_error(as, "an entry size needs the M flag (not supported otherwise)");
                return -1;
            }
            entsize = (uint64_t)es;
        }
    }
    if (end_of_args(as, p) < 0)
        return -1;
    if ((flags & SHF_MERGE) && entsize == 0) {
        as_error(as, "the M flag needs an entry size");
        return -1;
    }
    if ((flags & SHF_STRINGS) && !(flags & SHF_MERGE)) {
        as_error(as, "the S flag without M is not supported");
        return -1;
    }
    if (check_special_section(as, name, len, 1, typed, type, flags) < 0)
        return -1;
    return as_section(as, name, len, 1, type, flags, entsize);
}

/* .pushsection with the arguments of .section; .popsection returns to the section that
 * was current before the matching one. */
static int pushsection(struct as *as, const char *p)
{
    uint32_t from = as->cur;

    if (as->npushed == AS_MAX_PUSHED) {
        as_error(as, ".pushsection nested too deeply (more than %u levels)", AS_MAX_PUSHED);
        return -1;
    }
    if (section(as, p) < 0)
        return -1;
    as->pushed[as->npushed++] = from;
    return 0;
}

static int popsection(struct as *as, const char *p)
{
    if (end_of_args(as, p) < 0)
        return -1;
    if (as->npushed == 0) {
        as_error(as, ".popsection without .pushsection");
        return -1;
    }
    as->cur = as->pushed[--as->npushed];
    return 0;
}

/* A common symbol, or a .local one, whose label gets its address after the last line. */
static int is_common(const struct as *as, const struct as_sym *sym)
{
    size_t i;

    for (i = 0; sym->kind == SK_LABEL && i < as->lcomms.count; i++) {
        if (((struct as_lcomm *)as_vec_at(&as->lcomms, i))->sym == sym)
            return 1;
    }
    return sym->kind == SK_COMMON;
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
            if (bind == BIND_WEAK && sym->kind == SK_COMMON) {
                as_error(as, "symbol %s: a common symbol cannot be weak", sym->name);
                return -1;
            }
            if (bind == BIND_LOCAL && as_is_got(sym)) {
                as_error(as, "_GLOBAL_OFFSET_TABLE_ cannot be .local (not supported)");
                return -1;
            }
            sym->bind = (unsigned char)bind;
        } else {
            if (sym->vis != STV_DEFAULT && sym->vis != vis) {
                as_error(as, "symbol %s: second, different visibility (not supported)",
                         sym->name);
                return -1;
            }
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
        type = STT_FUNC;
    else if (e - t == 6 && memcmp(t, "object", 6) == 0)
        type = STT_OBJECT;
    else if (e - t == 6 && memcmp(t, "notype", 6) == 0)
        type = STT_NOTYPE;
    else {
        as_error(as, "symbol type %.*s is not supported", (int)(e - t), t);
        return -1;
    }
    if (end_of_args(as, e) < 0)
        return -1;
    if (sym->own_type && sym->type != type) {
        as_error(as, "symbol %s: conflicting .type", sym->name);
        return -1;
    }
    if (is_common(as, sym) && type != STT_OBJECT) {
        as_error(as, "symbol %s: a common symbol can only have the type @object", sym->name);
        return -1;
    }
    sym->type = (unsigned char)type;
    sym->own_type = 1;
    return 0;
}

static int size_directive(struct as *as, const char *p)
{
    struct as_sym *sym;
    struct as_value size;
    const char *q = as_skip_space(p), *name = q;

    if (as_is_symstart((unsigned char)*q)) {
        while (as_is_symchar((unsigned char)*q))
            q++;
    }
    /* as GNU as, the symbols of the expression get their place in the symbol table before
     * the one named first */
    if (q != name) {
        q = comma(q);
        if (q == NULL) {
            as_error(as, "expected , and a size");
            return -1;
        }
        if (as_parse_expr(as, &q, &size) < 0)
            return -1;
    }
    if (symbol_name(as, &p, &sym) < 0 || end_of_args(as, q) < 0 ||
        as_no_op(as, &size, "a .size") < 0)
        return -1;
    if (is_common(as, sym)) {
        as_error(as, "symbol %s: .size of a common symbol (not supported)", sym->name);
        return -1;
    }
    if (sym->own_size) {
        as_error(as, "symbol %s: second .size (not supported)", sym->name);
        return -1;
    }
    sym->size = size;
    sym->has_size = sym->own_size = 1;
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
    if (as_check_defined(as, sym) < 0)
        return -1;
    if (sym->own_size) {
        as_error(as, "symbol %s: .size of a common symbol (not supported)", sym->name);
        return -1;
    }
    if (sym->own_type && sym->type != STT_OBJECT) {
        as_error(as, "symbol %s: a common symbol can only have the type @object", sym->name);
        return -1;
    }
    if (sym->bind == BIND_WEAK) {
        as_error(as, "symbol %s: a common symbol cannot be weak", sym->name);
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
            sym->type = STT_OBJECT;
        if (!sym->has_size) {
            sym->has_size = sym->own_size = 1;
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

/* GNU as pads a mergeable section at its end, as .balign would, to the largest power of 2
 * that divides its entry size; the alignment of the section stays. */
int as_merge_finish(struct as *as)
{
    size_t i;

    for (i = 0; i < as->secs.count; i++) {
        struct as_sec *sec = as_sec(as, (uint32_t)i);
        uint64_t align = sec->align;
        unsigned p2 = 0;

        if (sec->entsize == 0)
            continue;
        while (((sec->entsize >> p2) & 1u) == 0)
            p2++;
        as->cur = (uint32_t)i;
        if (align_to(as, p2, -1, 0) < 0)
            return -1;
        sec->align = align;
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
        if (as_section(as, ".comment", 8, 1, SHT_PROGBITS,
                       SHF_MERGE | SHF_STRINGS, 1) < 0)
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
    if (is(name, len, ".pushsection"))
        return pushsection(as, args);
    if (is(name, len, ".popsection"))
        return popsection(as, args);
    if (is(name, len, ".globl") || is(name, len, ".global"))
        return symbol_list(as, args, BIND_GLOBAL, 0);
    if (is(name, len, ".weak"))
        return symbol_list(as, args, BIND_WEAK, 0);
    if (is(name, len, ".local"))
        return symbol_list(as, args, BIND_LOCAL, 0);
    if (is(name, len, ".hidden"))
        return symbol_list(as, args, BIND_NONE, STV_HIDDEN);
    if (is(name, len, ".protected"))
        return symbol_list(as, args, BIND_NONE, STV_PROTECTED);
    if (is(name, len, ".internal"))
        return symbol_list(as, args, BIND_NONE, STV_INTERNAL);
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
