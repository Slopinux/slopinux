/*
 * slopas: instructions. The operands are parsed (registers, $immediates, memory
 * references `disp(base,index,scale)`, branch targets, `*` indirect operands), the
 * rows of the mnemonic in the instruction table (astab.c) are tried in order and the
 * first that matches is encoded: prefixes (66 for 16-bit operands or as a mandatory
 * prefix, f2/f3, rep), REX (W for 64-bit operands, R/X/B for registers 8-15, and an
 * empty REX for %spl %bpl %sil %dil), the opcode, ModRM, SIB, displacement and
 * immediate, as the Intel manual (Vol. 2, ch. 2) defines them. Fields whose value is
 * not a constant become fixups; jmp and jcc to a label become relaxable items.
 */

#include <string.h>

#include "as.h"
#include "astab.h"

enum {
    K_NONE, K_R, K_RM, K_M, K_ACC, K_CL, K_ONE, K_I, K_I8S, K_I8, K_U8, K_I64,
    K_R8, K_R16, K_R32, K_R64, K_RM8, K_RM16, K_RM32, K_RM64,
    K_X, K_XM, K_ST0, K_STI, K_REL, K_IND
};

static const struct {
    const char *name;
    unsigned char cls;
} class_names[] = {
    { "r", K_R }, { "rm", K_RM }, { "m", K_M }, { "a", K_ACC }, { "cl", K_CL },
    { "1", K_ONE }, { "i", K_I }, { "i8s", K_I8S }, { "i8", K_I8 }, { "u8", K_U8 },
    { "i64", K_I64 },
    { "r8", K_R8 }, { "r16", K_R16 }, { "r32", K_R32 }, { "r64", K_R64 },
    { "rm8", K_RM8 }, { "rm16", K_RM16 }, { "rm32", K_RM32 }, { "rm64", K_RM64 },
    { "x", K_X }, { "xm", K_XM }, { "st0", K_ST0 }, { "sti", K_STI }, { "rel", K_REL },
    { "*rm64", K_IND },
};

#define SZ_B 1u
#define SZ_W 2u
#define SZ_L 4u
#define SZ_Q 8u

enum { MR_NONE, MR_REG, MR_EXT, MR_SAME };

struct crow {
    const char *name;
    size_t nlen;
    unsigned sizes;      /* SZ_* allowed; 0 for fixed-size rows */
    unsigned char cc;    /* condition-code family */
    unsigned char def64; /* default size q, no REX.W */
    unsigned char nops;
    unsigned char ops[3];
    unsigned char p66, prep, rexw;
    unsigned char opc[3];
    unsigned char nopc;
    unsigned char plus;  /* 0, 'r' (register), 'i' (%st index), 'c' (condition) */
    unsigned char modrm; /* MR_* */
    unsigned char ext;
    unsigned char x87;   /* sets the x87 feature bit of .note.gnu.property */
    unsigned char xmm;   /* sets the XMM feature bit (an x or xm class, or XMM) */
    int next;            /* next row of the same name, -1 */
};

#define MAX_ROWS 1024
#define NAME_HASH 1024
static struct crow crows[MAX_ROWS];
static int name_first[NAME_HASH];
static int compiled; /* 1 ok, -1 a bad row */
static unsigned bad_row;

static const char *const cc_names[16][3] = {
    { "o", 0, 0 }, { "no", 0, 0 }, { "b", "c", "nae" }, { "nb", "nc", "ae" },
    { "e", "z", 0 }, { "ne", "nz", 0 }, { "be", "na", 0 }, { "a", "nbe", 0 },
    { "s", 0, 0 }, { "ns", 0, 0 }, { "p", "pe", 0 }, { "np", "po", 0 },
    { "l", "nge", 0 }, { "ge", "nl", 0 }, { "le", "ng", 0 }, { "g", "nle", 0 },
};

static unsigned name_hash(const char *s, size_t len)
{
    unsigned h = 5381u;

    while (len--)
        h = h * 33u + (unsigned char)*s++;
    return h % NAME_HASH;
}

static int hexval(const char *s)
{
    int v = 0, i;

    for (i = 0; i < 2; i++) {
        char c = s[i];

        v *= 16;
        if (c >= '0' && c <= '9')
            v += c - '0';
        else if (c >= 'a' && c <= 'f')
            v += c - 'a' + 10;
        else
            return -1;
    }
    return v;
}

static int compile_row(const struct as_row *row, struct crow *c)
{
    const char *p;
    size_t i;

    memset(c, 0, sizeof *c);
    c->name = row->name;
    c->nlen = strlen(row->name);
    for (p = row->sizes; *p; p++) {
        switch (*p) {
        case 'b': c->sizes |= SZ_B; break;
        case 'w': c->sizes |= SZ_W; break;
        case 'l': c->sizes |= SZ_L; break;
        case 'q': c->sizes |= SZ_Q; break;
        case 'c': c->cc = 1; break;
        case 'D': c->def64 = 1; break;
        default: return -1;
        }
    }
    p = row->ops;
    while (*p) {
        const char *e = p;
        size_t k, len;
        int found = 0;

        while (*e && *e != ',')
            e++;
        len = (size_t)(e - p);
        for (k = 0; k < sizeof class_names / sizeof class_names[0]; k++) {
            if (strlen(class_names[k].name) == len && memcmp(class_names[k].name, p, len) == 0) {
                if (c->nops >= 3)
                    return -1;
                c->ops[c->nops++] = class_names[k].cls;
                found = 1;
                break;
            }
        }
        if (!found)
            return -1;
        p = *e ? e + 1 : e;
    }
    p = row->enc;
    while (*p) {
        const char *e = p;

        while (*e && *e != ' ')
            e++;
        if (e - p == 1 && *p == 'W') {
            c->rexw = 1;
        } else if (e - p == 3 && memcmp(p, "X87", 3) == 0) {
            c->x87 = 1;
        } else if (e - p == 3 && memcmp(p, "XMM", 3) == 0) {
            c->xmm = 1;
        } else if (*p == '/') {
            if (e - p == 2 && p[1] == 'r')
                c->modrm = MR_REG;
            else if (e - p == 3 && p[1] == 'r' && p[2] == 'r')
                c->modrm = MR_SAME;
            else if (e - p == 2 && p[1] >= '0' && p[1] <= '7') {
                c->modrm = MR_EXT;
                c->ext = (unsigned char)(p[1] - '0');
            } else
                return -1;
        } else {
            int v = hexval(p);

            if (v < 0)
                return -1;
            if (e - p == 2 && c->nopc == 0 && (v == 0x66 || v == 0xf2 || v == 0xf3) &&
                e[0] == ' ' && !c->p66 && !c->prep && (e[1] != '/' && e[1] != '\0')) {
                if (v == 0x66)
                    c->p66 = 1;
                else
                    c->prep = (unsigned char)v;
            } else {
                if (c->nopc >= 3)
                    return -1;
                c->opc[c->nopc++] = (unsigned char)v;
                if (e - p > 2) {
                    if (p[2] != '+')
                        return -1;
                    if (e - p == 4 && p[3] == 'r')
                        c->plus = 'r';
                    else if (e - p == 4 && p[3] == 'i')
                        c->plus = 'i';
                    else if (e - p == 5 && p[3] == 'c' && p[4] == 'c')
                        c->plus = 'c';
                    else
                        return -1;
                }
            }
        }
        p = *e ? e + 1 : e;
    }
    if (c->nopc == 0)
        return -1;
    for (i = 0; i < c->nops; i++) {
        if (c->ops[i] == K_NONE)
            return -1;
        if (c->ops[i] == K_X || c->ops[i] == K_XM)
            c->xmm = 1;
    }
    return 0;
}

static int compile_table(void)
{
    unsigned i;
    int last[NAME_HASH];

    if (compiled)
        return compiled;
    if (as_nrows > MAX_ROWS) {
        compiled = -1;
        return -1;
    }
    for (i = 0; i < NAME_HASH; i++)
        name_first[i] = last[i] = -1;
    for (i = 0; i < as_nrows; i++) {
        unsigned h;

        if (compile_row(&as_rows[i], &crows[i]) < 0) {
            bad_row = i;
            compiled = -1;
            return -1;
        }
        crows[i].next = -1;
        h = name_hash(crows[i].name, crows[i].nlen);
        if (name_first[h] < 0)
            name_first[h] = (int)i;
        else
            crows[last[h]].next = (int)i;
        last[h] = (int)i;
    }
    compiled = 1;
    return 1;
}

/* Registers. */
enum { RC_GPR, RC_XMM, RC_ST, RC_RIP };
#define RF_REX 1u  /* %spl %bpl %sil %dil: only with REX */
#define RF_HIGH 2u /* %ah %ch %dh %bh: never with REX */

struct reg {
    unsigned char cls, size, num, flags;
};

static const char *const legacy[4][8] = {
    { "al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil" },
    { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di" },
    { "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi" },
    { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi" },
};
static const char *const high8[4] = { "ah", "ch", "dh", "bh" };

static int name_eq(const char *s, size_t len, const char *what)
{
    return strlen(what) == len && memcmp(s, what, len) == 0;
}

/* A register name (without %); 0 if it is one slopas supports. */
static int find_reg(const char *s, size_t len, struct reg *r)
{
    static const unsigned char sizes[4] = { 1, 2, 4, 8 };
    int i, k;

    memset(r, 0, sizeof *r);
    r->cls = RC_GPR;
    for (k = 0; k < 4; k++) {
        for (i = 0; i < 8; i++) {
            if (name_eq(s, len, legacy[k][i])) {
                r->size = sizes[k];
                r->num = (unsigned char)i;
                r->flags = (k == 0 && i >= 4) ? RF_REX : 0;
                return 0;
            }
        }
    }
    for (i = 0; i < 4; i++) {
        if (name_eq(s, len, high8[i])) {
            r->size = 1;
            r->num = (unsigned char)(i + 4);
            r->flags = RF_HIGH;
            return 0;
        }
    }
    if (len >= 2 && s[0] == 'r' && s[1] >= '0' && s[1] <= '9') {
        unsigned n = 0;
        size_t j = 1;

        while (j < len && s[j] >= '0' && s[j] <= '9' && n < 100)
            n = n * 10u + (unsigned)(s[j++] - '0');
        if (n < 8 || n > 15 || (s[1] == '0') || j + 1 < len)
            return -1;
        r->num = (unsigned char)n;
        if (j == len)
            r->size = 8;
        else if (s[j] == 'd')
            r->size = 4;
        else if (s[j] == 'w')
            r->size = 2;
        else if (s[j] == 'b')
            r->size = 1;
        else
            return -1;
        return 0;
    }
    if (len >= 4 && memcmp(s, "xmm", 3) == 0) {
        unsigned n = (unsigned)(s[3] - '0');

        if (s[3] < '0' || s[3] > '9' || (len == 5 && (s[3] == '0' || s[4] < '0' || s[4] > '9')) ||
            len > 5)
            return -1;
        if (len == 5)
            n = n * 10u + (unsigned)(s[4] - '0');
        if (n > 15)
            return -1;
        r->cls = RC_XMM;
        r->num = (unsigned char)n;
        return 0;
    }
    if (name_eq(s, len, "rip")) {
        r->cls = RC_RIP;
        r->size = 8;
        return 0;
    }
    return -1;
}

enum { O_REG, O_IMM, O_MEM, O_EXPR };

struct opnd {
    unsigned char kind, star;
    struct reg reg;
    int has_base, has_index;
    struct reg base, index;
    unsigned scale; /* 1 2 4 8 */
    int has_disp;
    struct as_value v; /* immediate, displacement or branch target */
};

static int reg_operand(struct as *as, const char **pp, struct reg *r)
{
    const char *p = *pp + 1, *e = p;

    while ((*e >= 'a' && *e <= 'z') || (*e >= '0' && *e <= '9'))
        e++;
    if (e - p == 2 && p[0] == 's' && p[1] == 't') {
        memset(r, 0, sizeof *r);
        r->cls = RC_ST;
        p = as_skip_space(e);
        if (*p == '(') {
            p = as_skip_space(p + 1);
            if (*p < '0' || *p > '7' || *as_skip_space(p + 1) != ')') {
                const char *q = p;

                while (*q && *q != ')' && *q != ',' && q - p < 16)
                    q++;
                as_error(as, "invalid register %%st(%.*s)", (int)(q - p), p);
                return -1;
            }
            r->num = (unsigned char)(*p - '0');
            e = as_skip_space(p + 1) + 1;
        }
        *pp = e;
        return 0;
    }
    if (find_reg(p, (size_t)(e - p), r) < 0) {
        as_error(as, "unknown or unsupported register %%%.*s", (int)(e - p), p);
        return -1;
    }
    *pp = e;
    return 0;
}

/* Expression from text [s, e), a part of one line (so at most AS_MAX_LINE bytes). */
static int sub_expr(struct as *as, const char *s, const char *e, struct as_value *v)
{
    const char *p;
    size_t len = (size_t)(e - s);

    if (as->exprbuf == NULL)
        as->exprbuf = as_alloc(as, AS_MAX_LINE + 1u);
    if (as->exprbuf == NULL)
        return -1;
    if (len > AS_MAX_LINE) {
        as_error(as, "operand longer than a line");
        return -1;
    }
    memcpy(as->exprbuf, s, len);
    as->exprbuf[len] = '\0';
    p = as->exprbuf;
    if (as_parse_expr(as, &p, v) < 0)
        return -1;
    p = as_skip_space(p);
    if (*p != '\0') {
        as_error(as, "unexpected text in an operand: %s", p);
        return -1;
    }
    return 0;
}

static int parse_operand(struct as *as, const char *s, const char *e, struct opnd *op)
{
    memset(op, 0, sizeof *op);
    while (s < e && *s == ' ')
        s++;
    while (e > s && e[-1] == ' ')
        e--;
    if (s == e) {
        as_error(as, "missing operand");
        return -1;
    }
    if (*s == '*') {
        op->star = 1;
        s++;
        while (s < e && *s == ' ')
            s++;
    }
    if (*s == '%') {
        const char *p = s;

        if (reg_operand(as, &p, &op->reg) < 0)
            return -1;
        p = as_skip_space(p);
        if (p < e && *p == ':') {
            as_error(as, "segment override prefixes are not supported");
            return -1;
        }
        if (p != e) {
            as_error(as, "unexpected text after a register");
            return -1;
        }
        if (op->reg.cls == RC_RIP) {
            as_error(as, "%%rip is only valid as a base register");
            return -1;
        }
        op->kind = O_REG;
        return 0;
    }
    if (*s == '$') {
        if (op->star) {
            as_error(as, "an immediate cannot be indirect");
            return -1;
        }
        op->kind = O_IMM;
        return sub_expr(as, s + 1, e, &op->v);
    }
    if (e[-1] == ')') {
        const char *q = e - 1, *in;
        int depth = 0;

        for (;;) {
            if (*q == ')')
                depth++;
            else if (*q == '(' && --depth == 0)
                break;
            if (q == s) {
                as_error(as, "unbalanced parentheses in an operand");
                return -1;
            }
            q--;
        }
        in = as_skip_space(q + 1);
        if (*in == '%' || *in == ',') {
            const char *p = in;

            op->kind = O_MEM;
            if (q > s) {
                op->has_disp = 1;
                if (sub_expr(as, s, q, &op->v) < 0)
                    return -1;
            }
            if (*p == '%') {
                if (reg_operand(as, &p, &op->base) < 0)
                    return -1;
                op->has_base = 1;
                p = as_skip_space(p);
            }
            if (*p == ',') {
                p = as_skip_space(p + 1);
                if (*p == '%') {
                    if (reg_operand(as, &p, &op->index) < 0)
                        return -1;
                    op->has_index = 1;
                    p = as_skip_space(p);
                }
                op->scale = 1;
                if (*p == ',') {
                    const char *d = as_skip_space(p + 1);

                    if ((*d == '1' || *d == '2' || *d == '4' || *d == '8')) {
                        op->scale = (unsigned)(*d - '0');
                        p = as_skip_space(d + 1);
                    } else {
                        as_error(as, "scale factor must be 1, 2, 4 or 8");
                        return -1;
                    }
                }
                if (!op->has_index) {
                    as_error(as, "missing index register");
                    return -1;
                }
            }
            if (p != e - 1) {
                as_error(as, "invalid memory operand");
                return -1;
            }
            if (op->has_base && op->base.cls == RC_RIP) {
                if (op->has_index) {
                    as_error(as, "%%rip cannot be used with an index register");
                    return -1;
                }
            } else if ((op->has_base && (op->base.cls != RC_GPR || op->base.size != 8)) ||
                       (op->has_index && (op->index.cls != RC_GPR || op->index.size != 8))) {
                as_error(as, "address registers must be 64-bit general registers "
                         "(32-bit addressing is not supported)");
                return -1;
            }
            if (op->has_index && op->index.num == 4) {
                as_error(as, "%%rsp cannot be an index register");
                return -1;
            }
            return 0;
        }
    }
    op->kind = O_EXPR;
    return sub_expr(as, s, e, &op->v);
}

static int sized_class(unsigned char cls)
{
    return cls == K_R || cls == K_RM || cls == K_ACC;
}

static int is_mem(const struct opnd *op)
{
    return !op->star && (op->kind == O_MEM || op->kind == O_EXPR);
}

static int is_gpr(const struct opnd *op, unsigned size)
{
    return !op->star && op->kind == O_REG && op->reg.cls == RC_GPR && op->reg.size == size;
}

static int fits(int64_t v, int64_t lo, int64_t hi)
{
    return v >= lo && v <= hi;
}

/* Does the immediate fit the full immediate of operand size `size`? */
static int imm_fits(const struct opnd *op, unsigned size)
{
    int64_t v = op->v.c;

    if (!as_value_const(&op->v))
        return 1;
    switch (size) {
    case 1: return fits(v, -128, 255);
    case 2: return fits(v, -32768, 65535);
    case 4: return fits(v, INT32_MIN, UINT32_MAX);
    default: return fits(v, INT32_MIN, INT32_MAX);
    }
}

static int imm8s_fits(const struct opnd *op, unsigned size)
{
    int64_t v = op->v.c;

    if (!as_value_const(&op->v) || !imm_fits(op, size))
        return 0;
    if (size == 2)
        v = (int16_t)(uint16_t)(uint64_t)v;
    else if (size == 4)
        v = (int32_t)(uint32_t)(uint64_t)v;
    return fits(v, -128, 127);
}

static int match_op(unsigned char cls, const struct opnd *op, unsigned size)
{
    switch (cls) {
    case K_R: return is_gpr(op, size);
    case K_RM: return is_gpr(op, size) || is_mem(op);
    case K_M: return is_mem(op);
    case K_ACC: return is_gpr(op, size) && op->reg.num == 0;
    case K_CL: return is_gpr(op, 1) && op->reg.num == 1 && !(op->reg.flags & RF_HIGH);
    case K_ONE: return op->kind == O_IMM && as_value_const(&op->v) && op->v.c == 1;
    case K_I: return op->kind == O_IMM && imm_fits(op, size);
    case K_I8S: return op->kind == O_IMM && imm8s_fits(op, size);
    case K_I8: return op->kind == O_IMM && as_value_const(&op->v) && fits(op->v.c, -128, 255);
    case K_U8: return op->kind == O_IMM && as_value_const(&op->v) && fits(op->v.c, 0, 255);
    case K_I64: return op->kind == O_IMM;
    case K_R8: return is_gpr(op, 1);
    case K_R16: return is_gpr(op, 2);
    case K_R32: return is_gpr(op, 4);
    case K_R64: return is_gpr(op, 8);
    case K_RM8: return is_gpr(op, 1) || is_mem(op);
    case K_RM16: return is_gpr(op, 2) || is_mem(op);
    case K_RM32: return is_gpr(op, 4) || is_mem(op);
    case K_RM64: return is_gpr(op, 8) || is_mem(op);
    case K_X: return !op->star && op->kind == O_REG && op->reg.cls == RC_XMM;
    case K_XM: return (!op->star && op->kind == O_REG && op->reg.cls == RC_XMM) || is_mem(op);
    case K_ST0: return !op->star && op->kind == O_REG && op->reg.cls == RC_ST && op->reg.num == 0;
    case K_STI: return !op->star && op->kind == O_REG && op->reg.cls == RC_ST;
    case K_REL: return !op->star && op->kind == O_EXPR;
    case K_IND: return op->star && ((op->kind == O_REG && op->reg.cls == RC_GPR &&
                                     op->reg.size == 8) || op->kind == O_MEM ||
                                    op->kind == O_EXPR);
    default: return 0;
    }
}

/* The operand size for a row, or 0 if the row does not fit. */
static unsigned row_size(const struct crow *c, const struct opnd *ops, unsigned suffix,
                         int *nosize)
{
    unsigned size = 0, i;

    if (c->sizes == 0)
        return suffix ? 0 : 1;
    if (suffix) {
        size = suffix;
    } else {
        for (i = 0; i < c->nops; i++) {
            if (sized_class(c->ops[i]) && !ops[i].star && ops[i].kind == O_REG &&
                ops[i].reg.cls == RC_GPR) {
                if (size == 0)
                    size = ops[i].reg.size;
                else if (size != ops[i].reg.size)
                    return 0;
            }
        }
        if (size == 0) {
            if (c->def64 && (c->sizes & SZ_Q))
                size = 8;
            else {
                *nosize = 1;
                return 0;
            }
        }
    }
    return (c->sizes & size) ? size : 0;
}

static int row_matches(const struct crow *c, const struct opnd *ops, unsigned nops,
                       unsigned suffix, unsigned *size, int *nosize)
{
    unsigned i;

    if (c->nops != nops)
        return 0;
    *size = row_size(c, ops, suffix, nosize);
    if (*size == 0)
        return 0;
    for (i = 0; i < nops; i++) {
        if (!match_op(c->ops[i], &ops[i], *size))
            return 0;
    }
    return 1;
}

static int is_mem_class(unsigned char cls)
{
    return cls == K_RM || cls == K_M || cls == K_RM8 || cls == K_RM16 || cls == K_RM32 ||
           cls == K_RM64 || cls == K_XM || cls == K_IND;
}

static int is_reg_class(unsigned char cls)
{
    return cls == K_R || cls == K_R8 || cls == K_R16 || cls == K_R32 || cls == K_R64 ||
           cls == K_X || cls == K_STI;
}

struct enc {
    unsigned char buf[24];
    int n;
    int fix_off[2], fix_size[2], fix_kind[2];
    struct as_value fix_val[2];
    int nfix;
    unsigned rex;
    int need_rex, forbid_rex;
    int zext_disp; /* lea of 16 or 32 bits: the address is truncated, R_X86_64_32 */
};

static void put(struct enc *e, unsigned char b)
{
    e->buf[e->n++] = b;
}

static void put_le(struct enc *e, uint64_t v, int size)
{
    int i;

    for (i = 0; i < size; i++)
        put(e, (unsigned char)(v >> (8 * i)));
}

static void add_fix(struct enc *e, int size, int kind, const struct as_value *v)
{
    e->fix_off[e->nfix] = e->n;
    e->fix_size[e->nfix] = size;
    e->fix_kind[e->nfix] = kind;
    e->fix_val[e->nfix] = *v;
    e->nfix++;
    put_le(e, 0, size);
}

static void note_reg8(struct enc *e, const struct reg *r)
{
    if (r->cls == RC_GPR && r->size == 1) {
        if (r->flags & RF_REX)
            e->need_rex = 1;
        if (r->flags & RF_HIGH)
            e->forbid_rex = 1;
    }
}

/* ModRM, SIB and displacement for operand `op` as r/m, with reg field `regf`. */
static int modrm_bytes(struct as *as, struct enc *e, const struct opnd *op, unsigned regf)
{
    unsigned char modrm, sib = 0;
    int has_sib = 0, disp_size = 0, disp_kind = e->zext_disp ? FK_DATA : FK_S32;
    int64_t d = op->v.c;
    int sym = (op->kind == O_MEM && op->has_disp && !as_value_const(&op->v)) ||
              (op->kind == O_EXPR && !as_value_const(&op->v));

    regf &= 7u;
    if (op->kind == O_REG) {
        if (op->reg.num >= 8)
            e->rex |= 1u;
        note_reg8(e, &op->reg);
        put(e, (unsigned char)(0xc0u | regf << 3 | (op->reg.num & 7u)));
        return 0;
    }
    if (op->v.sub != NULL) {
        as_error(as, "a difference of symbols is not supported as a displacement");
        return -1;
    }
    if (!sym && !fits(d, INT32_MIN, INT32_MAX)) {
        as_error(as, "displacement %lld out of range", (long long)d);
        return -1;
    }
    if (op->kind == O_MEM && op->has_base && op->base.cls == RC_RIP) {
        modrm = (unsigned char)(regf << 3 | 5u);
        put(e, modrm);
        disp_size = 4;
        disp_kind = FK_PC32;
    } else if (op->kind == O_EXPR || !op->has_base) {
        modrm = (unsigned char)(regf << 3 | 4u);
        if (op->kind == O_MEM && op->has_index) {
            static const unsigned char ss[9] = { 0, 0, 1, 0, 2, 0, 0, 0, 3 };

            if (op->index.num >= 8)
                e->rex |= 2u;
            sib = (unsigned char)(ss[op->scale] << 6 | (op->index.num & 7u) << 3 | 5u);
        } else {
            sib = 0x25;
        }
        put(e, modrm);
        put(e, sib);
        disp_size = 4;
    } else {
        unsigned mod;

        if (op->base.num >= 8)
            e->rex |= 1u;
        if (sym)
            mod = 2;
        else if (d == 0 && (op->base.num & 7u) != 5u)
            mod = 0;
        else if (fits(d, -128, 127))
            mod = 1;
        else
            mod = 2;
        if (op->has_index || (op->base.num & 7u) == 4u) {
            static const unsigned char ss[9] = { 0, 0, 1, 0, 2, 0, 0, 0, 3 };
            unsigned idx = 4u;

            if (op->has_index) {
                idx = op->index.num & 7u;
                if (op->index.num >= 8)
                    e->rex |= 2u;
            }
            has_sib = 1;
            sib = (unsigned char)(ss[op->scale ? op->scale : 1] << 6 | idx << 3 |
                                  (op->base.num & 7u));
            modrm = (unsigned char)(mod << 6 | regf << 3 | 4u);
        } else {
            modrm = (unsigned char)(mod << 6 | regf << 3 | (op->base.num & 7u));
        }
        put(e, modrm);
        if (has_sib)
            put(e, sib);
        disp_size = mod == 1 ? 1 : mod == 2 ? 4 : 0;
    }
    if (disp_size == 0)
        return 0;
    if (sym || disp_kind == FK_PC32) {
        if (disp_kind == FK_PC32 && !op->has_disp) {
            put_le(e, 0, 4); /* (%rip): displacement 0 */
            return 0;
        }
        if (as_value_const(&op->v)) {
            put_le(e, (uint64_t)d, 4);
            return 0;
        }
        add_fix(e, 4, disp_kind, &op->v);
        return 0;
    }
    put_le(e, (uint64_t)d, disp_size);
    return 0;
}

static int imm_class(unsigned char cls)
{
    return cls == K_I || cls == K_I8S || cls == K_I8 || cls == K_U8 || cls == K_I64;
}

static int encode(struct as *as, const struct crow *c, const struct opnd *ops,
                  unsigned size, int cc, int rep)
{
    struct enc e;
    struct as_sec *sec = as_sec(as, as->cur);
    unsigned char opc[3];
    int rm = -1, reg = -1, plus_op = -1, i, w;
    unsigned regf = c->ext;
    size_t start;
    unsigned char tail[24];
    int ntail;

    memset(&e, 0, sizeof e);
    memcpy(opc, c->opc, sizeof opc);
    for (i = 0; i < c->nops; i++) {
        if (is_mem_class(c->ops[i]) && rm < 0)
            rm = i;
    }
    for (i = 0; i < c->nops; i++) {
        if (!is_reg_class(c->ops[i]) || i == rm)
            continue;
        if (c->modrm == MR_REG && rm < 0) {
            rm = i;
            continue;
        }
        if (reg < 0)
            reg = i;
    }
    if (c->plus) {
        for (i = 0; i < c->nops; i++) {
            if ((c->plus == 'r' && (c->ops[i] == K_R || c->ops[i] == K_R32 || c->ops[i] == K_R64)) ||
                (c->plus == 'i' && c->ops[i] == K_STI)) {
                plus_op = i;
                break;
            }
        }
    }
    if (c->modrm == MR_EXT && rm < 0)
        rm = reg, reg = -1;
    if (c->modrm == MR_SAME)
        rm = reg;
    /* the opcode register */
    if (c->plus == 'c') {
        opc[c->nopc - 1] = (unsigned char)(opc[c->nopc - 1] + cc);
    } else if (c->plus == 'i') {
        if (plus_op < 0)
            opc[c->nopc - 1] = (unsigned char)(opc[c->nopc - 1] + 1);
        else
            opc[c->nopc - 1] = (unsigned char)(opc[c->nopc - 1] + ops[plus_op].reg.num);
    } else if (c->plus == 'r') {
        if (plus_op < 0)
            return -1;
        opc[c->nopc - 1] = (unsigned char)(opc[c->nopc - 1] + (ops[plus_op].reg.num & 7u));
        if (ops[plus_op].reg.num >= 8)
            e.rex |= 1u;
        note_reg8(&e, &ops[plus_op].reg);
    }
    /* prefixes */
    if (c->p66 || (c->sizes && size == 2))
        put(&e, 0x66);
    if (rep)
        put(&e, 0xf3);
    if (c->prep)
        put(&e, c->prep);
    w = c->rexw || (c->sizes && size == 8 && !c->def64);
    /* body after the REX position: opcode, ModRM..., immediate */
    {
        struct enc body;

        memset(&body, 0, sizeof body);
        for (i = 0; i < c->nopc; i++)
            put(&body, opc[i]);
        if (c->modrm != MR_NONE) {
            if (c->modrm == MR_REG || c->modrm == MR_SAME) {
                if (reg < 0)
                    return -1;
                regf = ops[reg].reg.num;
                if (ops[reg].reg.num >= 8)
                    body.rex |= 4u;
                note_reg8(&body, &ops[reg].reg);
            }
            if (rm < 0)
                return -1;
            body.zext_disp = c->nlen == 3 && memcmp(c->name, "lea", 3) == 0 && size != 8;
            if (modrm_bytes(as, &body, &ops[rm], regf) < 0)
                return -1;
        }
        for (i = 0; i < c->nops; i++) {
            if (imm_class(c->ops[i])) {
                int isz = c->ops[i] == K_I64 ? 8
                          : (c->ops[i] == K_I8S || c->ops[i] == K_I8 || c->ops[i] == K_U8) ? 1
                          : size == 1 ? 1 : size == 2 ? 2 : 4;
                int kind = (isz == 4 && size == 8) ? FK_S32 : FK_DATA;

                if (as_value_const(&ops[i].v))
                    put_le(&body, (uint64_t)ops[i].v.c, isz);
                else
                    add_fix(&body, isz, kind, &ops[i].v);
            }
        }
        if (c->ops[0] == K_REL && c->nops == 1)
            add_fix(&body, 4, FK_BRANCH, &ops[0].v);
        e.rex |= body.rex;
        e.need_rex |= body.need_rex;
        e.forbid_rex |= body.forbid_rex;
        if (w)
            e.rex |= 8u;
        if ((e.rex || e.need_rex) && e.forbid_rex) {
            as_error(as, "%%ah, %%bh, %%ch or %%dh cannot be used in an instruction that "
                     "needs a REX prefix");
            return -1;
        }
        if (e.rex || e.need_rex)
            put(&e, (unsigned char)(0x40u | e.rex));
        ntail = body.n;
        memcpy(tail, body.buf, (size_t)ntail);
        for (i = 0; i < body.nfix; i++) {
            e.fix_off[i] = body.fix_off[i] + e.n;
            e.fix_size[i] = body.fix_size[i];
            e.fix_kind[i] = body.fix_kind[i];
            e.fix_val[i] = body.fix_val[i];
        }
        e.nfix = body.nfix;
        memcpy(e.buf + e.n, tail, (size_t)ntail);
        e.n += ntail;
    }
    start = (size_t)sec->fixed;
    for (i = 0; i < e.nfix; i++) {
        int64_t pcadj = e.n - e.fix_off[i];

        if (e.fix_kind[i] != FK_PC32 && e.fix_kind[i] != FK_BRANCH)
            pcadj = 0;
        if (as_add_fix(as, start + (size_t)e.fix_off[i], e.fix_size[i], e.fix_kind[i], pcadj,
                       &e.fix_val[i]) < 0)
            return -1;
    }
    if (as_emit(as, e.buf, (size_t)e.n, 0) < 0)
        return -1;
    return 0;
}

static int jump(struct as *as, const struct opnd *target, int cc)
{
    struct as_sec *sec = as_sec(as, as->cur);
    struct as_item *it;

    if (target->v.add == NULL || target->v.sub != NULL) {
        as_error(as, "jump target must be a symbol plus a constant (not supported otherwise)");
        return -1;
    }
    if (sec->type == 8u) {
        as_error(as, "instruction in section %s, which has no contents", sec->name);
        return -1;
    }
    it = as_add_item(as, cc < 0 ? IT_JMP : IT_JCC);
    if (it == NULL)
        return -1;
    it->cc = (unsigned char)(cc < 0 ? 0 : cc);
    it->target = target->v;
    sec->last_data = 0;
    return 0;
}

static int cc_index(const char *s, size_t len)
{
    int i, k;

    for (i = 0; i < 16; i++) {
        for (k = 0; k < 3; k++) {
            if (cc_names[i][k] != NULL && name_eq(s, len, cc_names[i][k]))
                return i;
        }
    }
    return -1;
}

static unsigned suffix_size(char c)
{
    return c == 'b' ? 1u : c == 'w' ? 2u : c == 'l' ? 4u : c == 'q' ? 8u : 0u;
}

/* Tries the rows named [name, name+nlen) with the given suffix/condition. Returns 1
 * when one was encoded, 0 when none matched, -1 on error. */
static int try_rows(struct as *as, const char *name, size_t nlen, int want_cc, int cc,
                    unsigned suffix, const struct opnd *ops, unsigned nops, int rep,
                    int *known, int *nosize)
{
    int i;

    for (i = name_first[name_hash(name, nlen)]; i >= 0; i = crows[i].next) {
        const struct crow *c = &crows[i];
        unsigned size;

        if (c->nlen != nlen || memcmp(c->name, name, nlen) != 0 || c->cc != (want_cc ? 1 : 0))
            continue;
        if (suffix && c->sizes == 0)
            continue;
        *known = 1;
        if (!row_matches(c, ops, nops, suffix, &size, nosize))
            continue;
        if (rep && !(name_eq(name, nlen, "movs") || name_eq(name, nlen, "stos"))) {
            as_error(as, "rep is only supported with movs and stos");
            return -1;
        }
        if (c->ops[0] == K_REL && nops == 1 && c->opc[0] != 0xe8)
            return jump(as, &ops[0], c->cc ? cc : -1) < 0 ? -1 : 1;
        if (c->x87)
            as->used_x87 = 1;
        if (c->xmm)
            as->used_xmm = 1;
        if (c->plus == 'r' && c->opc[0] == 0x90 && nops == 2 && ops[0].kind == O_REG &&
            ops[1].kind == O_REG && ops[0].reg.num == 0 && ops[1].reg.num == 0) {
            /* xchg of the accumulator with itself: in 64-bit mode 90 is nop, which would
               not clear the upper half of rax, so the 32-bit form takes 87 /r (SDM, XCHG);
               the 64-bit form changes nothing and is 90 without REX.W, as GNU as writes */
            struct crow same = *c;

            if (size == 4)
                continue;
            same.def64 = 1;
            return encode(as, &same, ops, size, cc, rep) < 0 ? -1 : 1;
        }
        return encode(as, c, ops, size, cc, rep) < 0 ? -1 : 1;
    }
    return 0;
}

int as_instruction(struct as *as, const char *mnem, size_t len, const char *args)
{
    struct opnd ops[3];
    unsigned nops = 0, i;
    int rep = 0, known = 0, nosize = 0, rc;
    static const char *const ccpre[3] = { "j", "set", "cmov" };
    const char *p;

    if (compile_table() < 0) {
        as_error(as, "internal error: instruction table row %u is invalid", bad_row);
        return -1;
    }
    if (name_eq(mnem, len, "rep") || name_eq(mnem, len, "repe") || name_eq(mnem, len, "repz")) {
        const char *e = args;

        while ((*e >= 'a' && *e <= 'z') || (*e >= '0' && *e <= '9'))
            e++;
        if (e == args) {
            as_error(as, "rep without an instruction");
            return -1;
        }
        rep = 1;
        mnem = args;
        len = (size_t)(e - args);
        args = as_skip_space(e);
    }
    if (name_eq(mnem, len, "lock") || name_eq(mnem, len, "repne") ||
        name_eq(mnem, len, "repnz") || name_eq(mnem, len, "rep") ||
        name_eq(mnem, len, "repe") || name_eq(mnem, len, "repz")) {
        as_error(as, "prefix %.*s is not supported here", (int)len, mnem);
        return -1;
    }
    /* operands, split at commas outside parentheses */
    p = args;
    while (*p != '\0') {
        const char *s = p;
        int depth = 0;

        while (*p != '\0' && (depth > 0 || *p != ',')) {
            if (*p == '(')
                depth++;
            else if (*p == ')')
                depth--;
            p++;
        }
        if (nops == 3) {
            as_error(as, "too many operands");
            return -1;
        }
        if (parse_operand(as, s, p, &ops[nops]) < 0)
            return -1;
        nops++;
        if (*p == ',') {
            p++;
            if (*as_skip_space(p) == '\0') {
                as_error(as, "missing operand after ','");
                return -1;
            }
        }
    }
    /* explicit name, then name + size suffix, then condition families */
    rc = try_rows(as, mnem, len, 0, 0, 0, ops, nops, rep, &known, &nosize);
    if (rc == 0 && len > 1 && suffix_size(mnem[len - 1]))
        rc = try_rows(as, mnem, len - 1, 0, 0, suffix_size(mnem[len - 1]), ops, nops, rep,
                      &known, &nosize);
    for (i = 0; rc == 0 && i < 3; i++) {
        size_t pl = strlen(ccpre[i]);
        int cc;

        if (len <= pl || memcmp(mnem, ccpre[i], pl) != 0)
            continue;
        cc = cc_index(mnem + pl, len - pl);
        if (cc >= 0)
            rc = try_rows(as, ccpre[i], pl, 1, cc, 0, ops, nops, rep, &known, &nosize);
        if (rc == 0 && len > pl + 1 && suffix_size(mnem[len - 1])) {
            cc = cc_index(mnem + pl, len - pl - 1);
            if (cc >= 0)
                rc = try_rows(as, ccpre[i], pl, 1, cc, suffix_size(mnem[len - 1]), ops, nops,
                              rep, &known, &nosize);
        }
    }
    if (rc < 0)
        return -1;
    if (rc == 0) {
        if (!known)
            as_error(as, "unknown or unsupported instruction %.*s", (int)len, mnem);
        else if (nosize)
            as_error(as, "%.*s: no size suffix and no register operand to give the operand "
                     "size", (int)len, mnem);
        else
            as_error(as, "invalid or unsupported operands for %.*s", (int)len, mnem);
        return -1;
    }
    as->insn_count++;
    return 0;
}
