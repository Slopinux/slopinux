/*
 * Lowering expressions to IR (ir.h): values, conversions, operators, conditions and
 * calls.
 *
 * lower_rvalue() gives the value of a scalar expression in a vreg, canonical for its
 * type (ir.h); lower_effect() evaluates an expression whose value is not used;
 * lower_cond() branches on a scalar condition without materialising it (`&&`, `||`,
 * `!` and comparisons become branches). An integer constant expression whose value
 * the analysis computed without error is a constant (`cst == CK_INT`, `cerr ==
 * CE_NONE`); one with a recorded error (a comma operator, an undefined evaluation) is
 * evaluated as ordinary code, as C17 asks where no constant is required (README §9).
 *
 * Conversions follow the N_CONV nodes and casts the analysis inserted; the operands of
 * a binary operator already have the common type. Recursion follows the tree, whose
 * depth the parser bounds (CC_MAX_TREE_DEPTH plus the inserted conversions).
 */

#include "ir.h"

/* Whether e is a constant whose value the analysis computed without error: an integer
 * constant expression, or an arithmetic constant expression with its value (an integer
 * or a floating value's bits, sconst.c). Such an expression is emitted as its value. */
int is_folded(const struct node *e)
{
    if (e->cerr != CE_NONE || e->ety == NULL)
        return 0;
    if (e->cst == CK_INT)
        return is_integer(e->ety);
    return e->cst == CK_ARITH && e->known && is_arith(e->ety);
}

int64_t const_i64(const struct node *e)
{
    return (int64_t)node_value(e).lo;
}

/* Whether the folded constant e (is_folded) is not zero; a NaN is not zero. */
static int folded_true(const struct node *e)
{
    if (is_floating(e->ety))
        return !fv_is_zero(fv_decode(e->ety->kind, e->ival, e->ihi));
    return node_value(e).lo != 0 || node_value(e).hi != 0;
}

static int signed_type(const struct type *t)
{
    return is_integer(t) && is_signed_kind(int_kind(t));
}

/* Makes a value received from outside (a parameter, a call's result: the ABI leaves
 * the bits above a narrow value unspecified) canonical for t. */
unsigned lower_canonical(struct cg *g, unsigned v, const struct type *t)
{
    uint64_t size = cg_size(t);

    if (v == 0 || !is_integer(t) || size >= 4)
        return v;
    return ir_ext(g, IT_I32, v, (int)size, t->kind != TY_BOOL && signed_type(t));
}

/* The value v of type `from` converted to type `to` (C17 6.3.1.2, 6.3.1.3, 6.3.2.3):
 * integers and pointers. Floating types never get here (cg_ir_type refuses them). */
unsigned lower_convert(struct cg *g, unsigned v, const struct type *from, const struct type *to)
{
    uint64_t fw, tw;
    int fs, ts, ft;

    if (v == 0 || g->failed)
        return 0;
    if (to->kind == TY_VOID)
        return 0;
    ft = ir_type_of(g, v);
    if (to->kind == TY_BOOL) {
        if (from->kind == TY_BOOL)
            return v;
        return ir_setcc(g, CC_NE, v, ir_const(g, ft, 0));
    }
    if (cg_ir_type(g, to, g->lfile, g->lline) == IT_NONE)
        return 0;
    fw = cg_size(from);
    tw = cg_size(to);
    fs = signed_type(from);
    ts = signed_type(to);
    if (tw < 4) {
        /* the canonical value of `from` is already canonical for `to` when every
         * value of `from` is a value of `to` */
        if (fw < tw && (fs == ts || !fs))
            return v;
        if (fw == tw && fs == ts)
            return v;
        return ir_ext(g, IT_I32, v, (int)tw, ts);
    }
    if (tw == 4)
        return ft == IT_I64 ? ir_trunc(g, v) : v;
    if (ft == IT_I64)
        return v;
    return ir_ext(g, IT_I64, v, 4, fs);
}

static unsigned convert_node(struct cg *g, struct node *e, const struct type *to)
{
    unsigned v = lower_rvalue(g, e);

    return lower_convert(g, v, e->ety, to);
}

/* ---------------------------------------------------------------- operators */

static int cc_of(int punct, int is_signed)
{
    switch (punct) {
    case P_LT: return is_signed ? CC_LT : CC_ULT;
    case P_GT: return is_signed ? CC_GT : CC_UGT;
    case P_LE: return is_signed ? CC_LE : CC_ULE;
    case P_GE: return is_signed ? CC_GE : CC_UGE;
    case P_EQ: return CC_EQ;
    default: return CC_NE;
    }
}

static int is_comparison(int punct)
{
    return punct == P_LT || punct == P_GT || punct == P_LE || punct == P_GE ||
           punct == P_EQ || punct == P_NE;
}

/* The IR operation of an arithmetic operator in a type of the given signedness. */
static int arith_op(int punct, int is_signed)
{
    switch (punct) {
    case P_PLUS: case P_ADD_ASSIGN: case P_INC: return IR_ADD;
    case P_MINUS: case P_SUB_ASSIGN: case P_DEC: return IR_SUB;
    case P_STAR: case P_MUL_ASSIGN: return IR_MUL;
    case P_SLASH: case P_DIV_ASSIGN: return is_signed ? IR_SDIV : IR_UDIV;
    case P_PERCENT: case P_MOD_ASSIGN: return is_signed ? IR_SREM : IR_UREM;
    case P_AMP: case P_AND_ASSIGN: return IR_AND;
    case P_PIPE: case P_OR_ASSIGN: return IR_OR;
    case P_CARET: case P_XOR_ASSIGN: return IR_XOR;
    case P_SHL: case P_SHL_ASSIGN: return IR_SHL;
    default: return is_signed ? IR_SAR : IR_SHR; /* >> >>= */
    }
}

/* Element size of the object type a pointer points to (the analysis allows pointer
 * arithmetic only on complete object types). */
static uint64_t elem_size(const struct type *p)
{
    return cg_size(p->base);
}

/* An integer index of type t scaled to a byte offset for pointer arithmetic (I64). */
static unsigned scaled_index(struct cg *g, unsigned i, const struct type *t, uint64_t size)
{
    unsigned v;

    if (i == 0)
        return 0;
    v = ir_type_of(g, i) == IT_I64 ? i : ir_ext(g, IT_I64, i, 4, signed_type(t));
    if (size == 1)
        return v;
    return ir_binop(g, IR_MUL, IT_I64, v, ir_const(g, IT_I64, (int64_t)size));
}

/* p + i or p - i: p a pointer value, i an integer value of type it. */
static unsigned pointer_step(struct cg *g, int op, unsigned p, const struct type *pt,
                             unsigned i, const struct type *it)
{
    unsigned off = scaled_index(g, i, it, elem_size(pt));

    if (off == 0)
        return 0;
    return ir_binop(g, op, IT_I64, p, off);
}

/* An arithmetic, bitwise or shift operation on two values of type t (shifts: b has
 * its own promoted type bt and is converted to a's IR type; the count's value is what
 * matters, C17 6.5.7p3). */
static unsigned arith(struct cg *g, int punct, const struct type *t, unsigned a, unsigned b,
                      const struct type *bt)
{
    int it = ir_type_of(g, a);
    int op = arith_op(punct, signed_type(t));

    if (a == 0 || b == 0)
        return 0;
    if (op == IR_SHL || op == IR_SAR || op == IR_SHR)
        b = lower_convert(g, b, bt, it == IT_I64 ? g->s->basic[TY_ULONG] : g->s->basic[TY_UINT]);
    return ir_binop(g, op, it, a, b);
}

static unsigned binary(struct cg *g, struct node *e)
{
    struct node *a = e->a, *b = e->b;
    const struct type *ta = a->ety, *tb = b->ety;
    unsigned va, vb;

    if (e->op == P_ANDAND || e->op == P_OROR || is_comparison(e->op)) {
        struct ir_block *t = ir_block(g), *f = ir_block(g), *end = ir_block(g);
        unsigned r = ir_vreg(g, IT_I32);
        struct ir_ins *i;

        lower_cond(g, e, t, f);
        ir_place(g, t);
        if ((i = ir_ins(g, IR_CONST, IT_I32)) != NULL) {
            i->dst = r;
            i->imm = 1;
        }
        ir_jmp(g, end);
        ir_place(g, f);
        if ((i = ir_ins(g, IR_CONST, IT_I32)) != NULL) {
            i->dst = r;
            i->imm = 0;
        }
        ir_place(g, end);
        return r;
    }
    if (is_pointer(ta) && is_pointer(tb)) { /* p - q */
        uint64_t size = elem_size(ta);

        va = lower_rvalue(g, a);
        vb = lower_rvalue(g, b);
        va = ir_binop(g, IR_SUB, IT_I64, va, vb);
        if (size == 1)
            return va;
        return ir_binop(g, IR_SDIV, IT_I64, va, ir_const(g, IT_I64, (int64_t)size));
    }
    if (is_pointer(ta)) {
        va = lower_rvalue(g, a);
        vb = lower_rvalue(g, b);
        return pointer_step(g, e->op == P_MINUS ? IR_SUB : IR_ADD, va, ta, vb, tb);
    }
    if (is_pointer(tb)) { /* i + p */
        va = lower_rvalue(g, a);
        vb = lower_rvalue(g, b);
        return pointer_step(g, IR_ADD, vb, tb, va, ta);
    }
    va = lower_rvalue(g, a);
    vb = lower_rvalue(g, b);
    return arith(g, e->op, e->ety, va, vb, tb);
}

/* ------------------------------------------------------------- conditions */

/* Branches to t when the scalar e is nonzero (true), else to f. */
void lower_cond(struct cg *g, struct node *e, struct ir_block *t, struct ir_block *f)
{
    unsigned v;

    if (g->failed)
        return;
    ir_located(g, e->file, e->line);
    if (is_folded(e)) {
        ir_jmp(g, folded_true(e) ? t : f);
        return;
    }
    if (e->kind == N_BINARY && (e->op == P_ANDAND || e->op == P_OROR)) {
        struct ir_block *mid = ir_block(g);

        if (e->op == P_ANDAND)
            lower_cond(g, e->a, mid, f);
        else
            lower_cond(g, e->a, t, mid);
        ir_place(g, mid);
        lower_cond(g, e->b, t, f);
        return;
    }
    if (e->kind == N_UNARY && e->op == P_NOT) {
        lower_cond(g, e->a, f, t);
        return;
    }
    if (e->kind == N_COMMA) {
        lower_effect(g, e->a);
        lower_cond(g, e->b, t, f);
        return;
    }
    if (e->kind == N_BINARY && is_comparison(e->op)) {
        const struct type *ta = e->a->ety;
        unsigned a = lower_rvalue(g, e->a), b = lower_rvalue(g, e->b);

        ir_brcmp(g, cc_of(e->op, signed_type(ta)), a, b, t, f);
        return;
    }
    v = lower_rvalue(g, e);
    if (v != 0)
        ir_br(g, v, t, f);
}

/* --------------------------------------------------------------- assignment */

unsigned lower_assign(struct cg *g, struct node *e)
{
    struct lval lv;
    struct type *lt = e->a->ety;
    unsigned v, old;

    if (is_struct_union(lt)) {
        unsigned src = lower_struct_value(g, e->b);
        uint64_t size = cg_size(lt);

        if (lower_lvalue(g, e->a, &lv) < 0)
            return 0;
        if (src != 0 && size != 0)
            lower_copy(g, &lv.mem, src, size);
        return ir_addr(g, &lv.mem);
    }
    if (e->op == P_ASSIGN) {
        v = lower_rvalue(g, e->b);
        if (lower_lvalue(g, e->a, &lv) < 0)
            return 0;
        return lower_store(g, &lv, v);
    }
    if (lower_lvalue(g, e->a, &lv) < 0)
        return 0;
    old = lower_load(g, &lv);
    if (is_pointer(lt)) { /* p += i, p -= i */
        v = lower_rvalue(g, e->b);
        v = pointer_step(g, e->op == P_SUB_ASSIGN ? IR_SUB : IR_ADD, old, lt, v, e->b->ety);
        return lower_store(g, &lv, v);
    }
    old = lower_convert(g, old, lt, e->cty);
    v = lower_rvalue(g, e->b);
    v = arith(g, e->op, e->cty, old, v, e->b->ety);
    v = lower_convert(g, v, e->cty, lt);
    return lower_store(g, &lv, v);
}

/* ++ and -- (prefix and postfix) on integers and pointers. */
static unsigned incdec(struct cg *g, struct node *e, int punct, int postfix)
{
    struct lval lv;
    struct type *t = e->a->ety;
    unsigned old, v;

    if (lower_lvalue(g, e->a, &lv) < 0)
        return 0;
    old = lower_load(g, &lv);
    if (is_pointer(t)) {
        v = ir_binop(g, punct == P_INC ? IR_ADD : IR_SUB, IT_I64, old,
                     ir_const(g, IT_I64, (int64_t)elem_size(t)));
    } else {
        /* computed in the promoted type, converted back (a _Bool becomes 0 or 1) */
        struct type *pt = promoted(g->s, unqual(g->s, t));
        unsigned w = lower_convert(g, old, t, pt);

        v = ir_binop(g, punct == P_INC ? IR_ADD : IR_SUB, ir_type_of(g, w), w,
                     ir_const(g, ir_type_of(g, w), 1));
        v = lower_convert(g, v, pt, t);
    }
    v = lower_store(g, &lv, v);
    return postfix ? old : v;
}

/* --------------------------------------------------------------------- calls */

/* The direct target of a call (a function designator), or NULL. */
static struct decl *direct_callee(const struct node *f)
{
    while (f->kind == N_CONV && f->op == CV_FUNC)
        f = f->a;
    while (f->kind == N_GENERIC && f->c != NULL)
        f = f->c;
    if (f->kind == N_IDENT && f->decl != NULL && f->decl->kind == D_FUNC)
        return f->decl;
    return NULL;
}

static unsigned call(struct cg *g, struct node *e)
{
    struct type *pt = e->a->ety, *ft;
    struct decl *callee;
    struct node *arg;
    unsigned n = 0, k, fv = 0, *args;
    struct ir_ins *i;
    int rt = IT_NONE;
    unsigned dst = 0;

    if (pt == NULL || pt->kind != TY_POINTER || pt->base->kind != TY_FUNC) {
        cg_error(g, e->file, e->line, "internal error: call through a non-function type");
        return 0;
    }
    ft = pt->base;
    if (cg_check_func_type(g, ft, e->file, e->line, 1) < 0)
        return 0;
    for (arg = e->b; arg != NULL; arg = arg->next) {
        if (is_struct_union(arg->ety)) {
            cg_unsupported(g, arg->file, arg->line, "structure or union passed by value "
                           "(sub-item 14f)");
            return 0;
        }
        if (cg_ir_type(g, arg->ety, arg->file, arg->line) == IT_NONE)
            return 0;
        n++;
    }
    callee = direct_callee(e->a);
    if (callee == NULL)
        fv = lower_rvalue(g, e->a);
    args = ir_alloc(g, (n == 0 ? 1 : n) * sizeof *args);
    if (args == NULL)
        return 0;
    for (arg = e->b, k = 0; arg != NULL; arg = arg->next, k++) {
        args[k] = lower_rvalue(g, arg);
        if (args[k] == 0)
            return 0;
    }
    if (!is_void(ft->base)) {
        rt = cg_ir_type(g, ft->base, e->file, e->line);
        if (rt == IT_NONE)
            return 0;
        dst = ir_vreg(g, rt);
    }
    ir_located(g, e->file, e->line);
    i = ir_ins(g, IR_CALL, rt);
    if (i == NULL)
        return 0;
    i->dst = dst;
    i->args = args;
    i->nargs = n;
    if (callee != NULL)
        i->sym = cg_decl_sym(g, callee);
    else
        i->a = fv;
    /* a callee without a prototype may be variadic (the call would be undefined, C17
     * 6.5.2.2p6, but GCC keeps such calls working): %al gets the number of vector
     * registers used, 0, as the ABI asks of calls to variadic functions */
    i->sign = ft->proto != FN_PROTOTYPE;
    if (dst == 0)
        return 0;
    return lower_canonical(g, dst, ft->base);
}

/* ----------------------------------------------------------------- values */

unsigned lower_conditional(struct cg *g, struct node *e)
{
    struct ir_block *t = ir_block(g), *f = ir_block(g), *end = ir_block(g);
    unsigned r = 0, v;
    int is_void_type = e->ety->kind == TY_VOID, is_agg = is_struct_union(e->ety);

    if (!is_void_type)
        r = ir_vreg(g, is_agg ? IT_I64 : cg_ir_type(g, e->ety, e->file, e->line));
    lower_cond(g, e->a, t, f);
    ir_place(g, t);
    if (is_void_type)
        lower_effect(g, e->b);
    else if ((v = is_agg ? lower_struct_value(g, e->b) : convert_node(g, e->b, e->ety)) != 0)
        ir_copy_to(g, r, v);
    ir_jmp(g, end);
    ir_place(g, f);
    if (is_void_type)
        lower_effect(g, e->c);
    else if ((v = is_agg ? lower_struct_value(g, e->c) : convert_node(g, e->c, e->ety)) != 0)
        ir_copy_to(g, r, v);
    ir_place(g, end);
    return r;
}

static unsigned conversion(struct cg *g, struct node *e)
{
    switch (e->op) {
    case CV_DECAY: case CV_FUNC:
        return lower_address(g, e->a);
    default:
        if (is_struct_union(e->ety))
            return lower_struct_value(g, e->a);
        return convert_node(g, e->a, e->ety);
    }
}

static unsigned builtin(struct cg *g, struct node *e)
{
    const struct builtin_info *b = builtin_info(e->builtin);
    char what[96];

    (void)snprintf(what, sizeof what, "%s (sub-item %s)", b != NULL ? b->name : "builtin",
                   e->builtin >= B_HUGE_VAL && e->builtin <= B_FPCLASSIFY ? "14e" : "14f");
    cg_unsupported(g, e->file, e->line, what);
    return 0;
}

static unsigned unary(struct cg *g, struct node *e)
{
    unsigned v;
    int t;

    switch (e->op) {
    case P_AMP:
        return lower_address(g, e->a);
    case P_STAR: {
        struct lval lv;

        if (e->ety->kind == TY_FUNC)
            return lower_rvalue(g, e->a);
        if (lower_lvalue(g, e, &lv) < 0)
            return 0;
        return lower_load(g, &lv);
    }
    case P_PLUS:
        return lower_rvalue(g, e->a);
    case P_MINUS: case P_TILDE:
        v = lower_rvalue(g, e->a);
        t = ir_type_of(g, v);
        if (v == 0 || t == IT_NONE)
            return 0;
        return ir_unop(g, e->op == P_MINUS ? IR_NEG : IR_NOT, t, v);
    case P_NOT:
        v = lower_rvalue(g, e->a);
        if (v == 0)
            return 0;
        return ir_setcc(g, CC_EQ, v, ir_const(g, ir_type_of(g, v), 0));
    case P_INC: case P_DEC:
        return incdec(g, e, e->op, 0);
    default:
        cg_error(g, e->file, e->line, "internal error: unknown unary operator");
        return 0;
    }
}

/* The value of scalar expression e (0 for void or after an error). */
unsigned lower_rvalue(struct cg *g, struct node *e)
{
    int t;

    if (g->failed || e == NULL)
        return 0;
    ir_located(g, e->file, e->line);
    if (e->ety == NULL) {
        cg_error(g, e->file, e->line, "internal error: expression without a type");
        return 0;
    }
    if (e->ety->kind == TY_VOID) {
        lower_effect(g, e);
        return 0;
    }
    if (is_folded(e)) {
        t = cg_ir_type(g, e->ety, e->file, e->line);
        return t == IT_NONE ? 0 : ir_const(g, t, const_i64(e));
    }
    if (is_struct_union(e->ety))
        return lower_struct_value(g, e);
    if (e->ety->kind == TY_ARRAY)
        return lower_address(g, e);
    if (e->kind != N_CONV && e->kind != N_CAST && e->ety->kind != TY_FUNC &&
        cg_ir_type(g, e->ety, e->file, e->line) == IT_NONE)
        return 0;
    switch (e->kind) {
    case N_IDENT: case N_INDEX: case N_MEMBER: case N_COMPOUND: case N_STRING: {
        struct lval lv;

        if (e->ety->kind == TY_FUNC)
            return lower_address(g, e);
        if (lower_lvalue(g, e, &lv) < 0)
            return 0;
        return lower_load(g, &lv);
    }
    case N_FLOAT:
        cg_unsupported(g, e->file, e->line, "floating-point code (sub-item 14e)");
        return 0;
    case N_INT: case N_CHAR:
        return ir_const(g, cg_ir_type(g, e->ety, e->file, e->line), const_i64(e));
    case N_GENERIC:
        return lower_rvalue(g, e->c);
    case N_CALL:
        return call(g, e);
    case N_POSTINC: case N_POSTDEC:
        return incdec(g, e, e->kind == N_POSTINC ? P_INC : P_DEC, 1);
    case N_UNARY:
        return unary(g, e);
    case N_CAST:
        if (is_floating(e->a->ety) || is_floating(e->ety)) {
            cg_unsupported(g, e->file, e->line, "floating-point code (sub-item 14e)");
            return 0;
        }
        return convert_node(g, e->a, e->ety);
    case N_BINARY:
        return binary(g, e);
    case N_COND:
        return lower_conditional(g, e);
    case N_ASSIGN:
        return lower_assign(g, e);
    case N_COMMA:
        lower_effect(g, e->a);
        return lower_rvalue(g, e->b);
    case N_CONV:
        if ((is_floating(e->a->ety) || is_floating(e->ety)) && e->op != CV_DECAY &&
            e->op != CV_FUNC) {
            cg_unsupported(g, e->file, e->line, "floating-point code (sub-item 14e)");
            return 0;
        }
        return conversion(g, e);
    case N_BUILTIN:
        return builtin(g, e);
    case N_SIZEOF_EXPR: case N_SIZEOF_TYPE: case N_ALIGNOF:
    default:
        cg_error(g, e->file, e->line, "internal error: cannot generate code for this "
                 "expression");
        return 0;
    }
}

/* Evaluates e for its side effects only. */
void lower_effect(struct cg *g, struct node *e)
{
    if (g->failed || e == NULL)
        return;
    ir_located(g, e->file, e->line);
    if (is_folded(e))
        return;
    switch (e->kind) {
    case N_COMMA:
        lower_effect(g, e->a);
        lower_effect(g, e->b);
        return;
    case N_CAST:
        if (e->ety->kind == TY_VOID) {
            lower_effect(g, e->a);
            return;
        }
        break;
    case N_COND:
        if (e->ety->kind == TY_VOID) {
            (void)lower_conditional(g, e);
            return;
        }
        break;
    case N_CALL:
        (void)call(g, e);
        return;
    case N_ASSIGN:
        (void)lower_assign(g, e);
        return;
    case N_IDENT: case N_STRING: case N_SIZEOF_EXPR: case N_SIZEOF_TYPE: case N_ALIGNOF:
        /* nothing to evaluate, unless a volatile object is read (C17 5.1.2.3p2) */
        if (e->kind != N_IDENT || e->ety == NULL || !(e->ety->quals & Q_VOLATILE) ||
            !is_scalar(e->ety))
            return;
        break;
    default:
        break;
    }
    if (e->ety != NULL && e->ety->kind == TY_VOID) {
        if (e->kind == N_CONV || e->kind == N_GENERIC)
            lower_effect(g, e->kind == N_CONV ? e->a : e->c);
        else if (e->kind == N_BUILTIN)
            (void)builtin(g, e);
        else
            cg_error(g, e->file, e->line, "internal error: void expression");
        return;
    }
    if (e->ety != NULL && (is_struct_union(e->ety) || e->ety->kind == TY_ARRAY)) {
        (void)lower_address(g, e);
        return;
    }
    (void)lower_rvalue(g, e);
}
