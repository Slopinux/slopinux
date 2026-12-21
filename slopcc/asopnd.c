/*
 * slopas: operands of instructions. Register names (the 8-, 16-, 32- and 64-bit
 * general registers including %r8-%r15 and the REX-only and high-byte ones, %xmm0-15,
 * %st and %st(i), %rip), $immediates, memory references `disp(base,index,scale)` with
 * 64-bit address registers, the %fs segment override before a memory reference (the
 * thread pointer; `%fs:0`, `%fs:x@tpoff`, `%fs:8(%rax)`), and expressions; asinsn.c
 * matches them against the rows.
 */

#include <string.h>

#include "as.h"
#include "asopnd.h"

static const char *const legacy[4][8] = {
    { "al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil" },
    { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di" },
    { "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi" },
    { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi" },
};
static const char *const high8[4] = { "ah", "ch", "dh", "bh" };

/* A register name (without %); 0 if it is one slopas supports. */
static int find_reg(const char *s, size_t len, struct reg *r)
{
    static const unsigned char sizes[4] = { 1, 2, 4, 8 };
    int i, k;

    memset(r, 0, sizeof *r);
    r->cls = RC_GPR;
    for (k = 0; k < 4; k++) {
        for (i = 0; i < 8; i++) {
            if (as_name_eq(s, len, legacy[k][i])) {
                r->size = sizes[k];
                r->num = (unsigned char)i;
                r->flags = (k == 0 && i >= 4) ? RF_REX : 0;
                return 0;
            }
        }
    }
    for (i = 0; i < 4; i++) {
        if (as_name_eq(s, len, high8[i])) {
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
    if (as_name_eq(s, len, "rip")) {
        r->cls = RC_RIP;
        r->size = 8;
        return 0;
    }
    return -1;
}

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
        /* Name the register as written: registers are lower case only, but the
         * diagnostic shows upper-case letters and underscores too. */
        while ((*e >= 'a' && *e <= 'z') || (*e >= 'A' && *e <= 'Z') ||
               (*e >= '0' && *e <= '9') || *e == '_')
            e++;
        as_error(as, "unknown or unsupported register %%%.*s", (int)(e - p), p);
        return -1;
    }
    *pp = e;
    return 0;
}

/* Expression from text [s, e), a part of one line (so at most as->maxline bytes). */
static int sub_expr(struct as *as, const char *s, const char *e, struct as_value *v)
{
    const char *p;
    size_t len = (size_t)(e - s);

    if (as->exprbuf == NULL)
        as->exprbuf = as_alloc(as, as->maxline + 1u);
    if (as->exprbuf == NULL)
        return -1;
    if (len > as->maxline) {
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

/* The text after `%fs:` (spaces around the colon allowed, as GNU as), or NULL when the
 * operand does not start with that override. */
static const char *after_fs(const char *s)
{
    const char *p = s + 3;

    if (strncmp(s, "%fs", 3) != 0 || as_is_symchar((unsigned char)*p))
        return NULL;
    p = as_skip_space(p);
    return *p == ':' ? as_skip_space(p + 1) : NULL;
}

static int parse_operand(struct as *as, const char *s, const char *e, struct opnd *op);

int as_parse_operand(struct as *as, const char *s, const char *e, struct opnd *op)
{
    memset(op, 0, sizeof *op);
    if (parse_operand(as, s, e, op) < 0)
        return -1;
    if (!op->fs)
        return 0;
    /* What thread-local accesses need (D-142 choice 27); GNU as takes more. */
    if (op->has_base && op->base.cls == RC_RIP) {
        as_error(as, "%%fs with a %%rip-relative address is not supported");
        return -1;
    }
    if (op->v.add != NULL && op->v.op != OP_TPOFF) {
        as_error(as, "an address in %%fs can only use a symbol with @tpoff");
        return -1;
    }
    return 0;
}

static int parse_operand(struct as *as, const char *s, const char *e, struct opnd *op)
{
    const char *fs;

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
    fs = after_fs(s);
    if (fs != NULL) {
        op->fs = 1;
        s = fs;
        if (s >= e || *s == '%' || *s == '$' || *s == '*') {
            as_error(as, "expected a memory operand after %%fs:");
            return -1;
        }
    }
    if (*s == '%') {
        const char *p = s;

        if (reg_operand(as, &p, &op->reg) < 0)
            return -1;
        while (p < e && *p == ' ')
            p++;
        if (p < e && *p == ':') {
            as_error(as, "only %%fs can be a segment override");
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

