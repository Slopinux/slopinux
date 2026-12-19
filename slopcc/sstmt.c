/*
 * Statements and function definitions (C17 6.8, 6.9.1).
 *
 * Checked here: controlling expressions are scalars (if, while, do, for) or integers
 * (switch, promoted; each case label is an integer constant expression converted to
 * the promoted type, no two equal, at most one default, both only inside a switch);
 * continue only in a loop, break in a loop or switch; return with an expression only
 * in a function not returning void and converted as if by assignment, without one
 * only there; labels unique in a function and every goto target defined; a for
 * statement declares only auto or register objects; the parameters of a definition
 * are named and complete, its return type void or a complete object type other than
 * an array.
 *
 * Labels use the identifier's label slot (ident->label, valid while label_fn is the
 * current function), and case values are sorted once per switch, so neither check is
 * quadratic in the size of the function.
 */

#include <string.h>

#include "sema.h"

static void stmt(struct sema *s, struct node *n);

static int has_other_attr(const struct attr *a, int kind)
{
    for (; a != NULL; a = a->next) {
        if (a->kind != kind)
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------- switch */

static void add_case(struct sema *s, struct switch_ctx *sw, struct cint v, struct node *at)
{
    if (sw->ncases == sw->cap) {
        size_t cap = sw->cap == 0 ? 16 : sw->cap * 2;
        struct sw_case *n = salloc(s, cap * sizeof *n);

        if (n == NULL)
            return;
        if (sw->ncases != 0)
            memcpy(n, sw->cases, sw->ncases * sizeof *n);
        sw->cases = n;
        sw->cap = cap;
    }
    sw->cases[sw->ncases].value = v;
    sw->cases[sw->ncases].at = at;
    sw->ncases++;
}

/* Merge sort by value (signed or not), then by source order; reports duplicates. */
static void check_cases(struct sema *s, struct switch_ctx *sw)
{
    int sg = is_signed_kind(int_kind(sw->type));
    size_t n = sw->ncases, width, i;
    struct sw_case *a = sw->cases, *tmp;

    if (n < 2)
        return;
    tmp = salloc(s, n * sizeof *tmp);
    if (tmp == NULL)
        return;
    for (width = 1; width < n; width *= 2) {
        for (i = 0; i < n; i += 2 * width) {
            size_t lo = i, mid = i + width < n ? i + width : n;
            size_t hi = i + 2 * width < n ? i + 2 * width : n, l = lo, r = mid, k = lo;

            while (l < mid && r < hi)
                tmp[k++] = ci_cmp(a[r].value, a[l].value, sg) < 0 ? a[r++] : a[l++];
            while (l < mid)
                tmp[k++] = a[l++];
            while (r < hi)
                tmp[k++] = a[r++];
        }
        memcpy(a, tmp, n * sizeof *a);
    }
    for (i = 1; i < n; i++) {
        if (ci_eq(a[i].value, a[i - 1].value)) {
            char text[48];

            if (ci_to_text(a[i].value, sg, text, sizeof text) < 0)
                text[0] = '\0';
            serr(s, a[i].at, "duplicate case value %s (C17 6.8.4.2p3)", text);
            return;
        }
    }
}

static void switch_stmt(struct sema *s, struct node *n)
{
    struct switch_ctx sw;
    struct node *c = rexpr(s, n->a);

    memset(&sw, 0, sizeof sw);
    if (!is_error(c->ety) && !is_integer(c->ety)) {
        serr(s, c, "switch quantity has type '%s', not an integer type (C17 6.8.4.2p1)",
             type_str(s, c->ety));
        c->ety = s->err;
    }
    if (!is_error(c->ety))
        c = convert(s, c, promoted(s, c->ety), CV_PROMOTE);
    n->a = c;
    sw.type = is_error(c->ety) ? s->err : c->ety;
    sw.outer = s->sw;
    s->sw = &sw;
    s->breaks++;
    stmt(s, n->b);
    s->breaks--;
    s->sw = sw.outer;
    if (!is_error(sw.type))
        check_cases(s, &sw);
}

static void case_label(struct sema *s, struct node *n)
{
    struct node *e = rexpr(s, n->a);
    struct cint v;

    n->a = e;
    if (s->sw == NULL) {
        serr(s, n, "case label not within a switch statement (C17 6.8.1p2)");
    } else if (!is_error(e->ety) && !is_error(s->sw->type)) {
        if (!is_integer(e->ety) || e->cst != CK_INT) {
            serr(s, e, "case label is not an integer constant expression (C17 6.8.4.2p3)");
        } else if (const_int(s, e, "case label", &v) == 0) {
            int k = int_kind(s->sw->type);

            /* converted to the promoted type of the controlling expression (p5) */
            v = ci_wrap(v, kind_width(k), is_signed_kind(k));
            n->a = convert(s, e, s->sw->type, CV_ARITH);
            set_value(n->a, v);
            add_case(s, s->sw, v, n);
        }
    }
}

/* ------------------------------------------------------------- statements */

static struct binding *reverse_bindings(struct binding *b)
{
    struct binding *done = NULL;

    while (b != NULL) {
        struct binding *next = b->scope_next;

        b->scope_next = done;
        done = b;
        b = next;
    }
    return done;
}

/*
 * 6.8.5p3: the declaration of a for statement declares only objects, so no tag and no
 * enumeration constant, also not inside one of its expressions or inside a static
 * assertion there (`int i = sizeof(struct S { int a; })`). What it declared is the
 * part of the for statement's scope that the parser recorded as for_decl (the other
 * clauses may declare tags: 6.8.5p3 does not cover them). One error per tag (bound
 * once), and per enum without a tag, in source order; ordinary identifiers other than enumeration
 * constants are the declaration's own declarators, checked by for_stmt.
 */
static void for_tags(struct sema *s, struct node *n)
{
    struct binding *list = reverse_bindings(n->scope->for_decl), *b;

    for (b = list; b != NULL; b = b->scope_next) {
        const struct tag *t = b->is_tag ? b->tag
                              : b->decl != NULL && b->decl->kind == D_ENUMCONST
                              ? b->decl->deftag : NULL;

        /* an enum without a tag is reported at its first enumerator */
        if (t == NULL || (!b->is_tag && (t->name != NULL || b->decl != t->enumerators)))
            continue;
        if (t->name != NULL)
            serr(s, n->a, "a for statement may only declare objects, not the tag '%s %s' "
                 "(C17 6.8.5p3)", t->kind == TY_STRUCT ? "struct" : t->kind == TY_UNION
                 ? "union" : "enum", t->name->name);
        else
            serr(s, n->a, "a for statement may only declare objects, not enumeration "
                 "constants (C17 6.8.5p3)");
    }
    /* the scope's newer bindings still point at for_decl's binding */
    (void)reverse_bindings(list);
}

static void for_stmt(struct sema *s, struct node *n)
{
    if (n->a != NULL) {
        if (n->a->kind == N_DECL) {
            struct decl *d;

            for (d = n->a->decl; d != NULL; d = d->next) {
                if (d->kind != D_VAR || (d->storage != SC_NONE && d->storage != SC_AUTO &&
                                         d->storage != SC_REGISTER) || d->thread_local) {
                    serr_decl(s, d, "a for statement may only declare objects with storage "
                              "class auto or register ('%s', C17 6.8.5p3)",
                              d->name != NULL ? d->name->name : "?");
                    d->analysed = 1;
                }
            }
            for_tags(s, n);
            declaration(s, n->a, 0);
        } else if (n->a->kind == N_STATIC_ASSERT) {
            for_tags(s, n);
            n->a->a = static_assertion(s, n->a->a, n->a->b, n->a->file, n->a->line);
        } else {
            n->a->a = expr(s, n->a->a);
        }
    }
    if (n->b != NULL)
        n->b = scalar_cond(s, n->b, "the controlling expression of 'for'");
    if (n->c != NULL)
        n->c = expr(s, n->c);
    s->loops++;
    s->breaks++;
    stmt(s, n->d);
    s->loops--;
    s->breaks--;
}

static void return_stmt(struct sema *s, struct node *n)
{
    if (s->func == NULL)
        return;
    if (n->a != NULL) {
        if (is_void(s->ret)) {
            n->a = expr(s, n->a);
            serr(s, n, "'return' with a value in function '%s' returning void "
                 "(C17 6.8.6.4p1)", s->func->name->name);
            return;
        }
        n->a = assign_conv(s, expr(s, n->a), s->ret, "returning", n);
    } else if (!is_void(s->ret) && !is_error(s->ret)) {
        serr(s, n, "'return' without a value in function '%s' returning '%s' "
             "(C17 6.8.6.4p1)", s->func->name->name, type_str(s, s->ret));
    }
}

static int constraint_has(const struct node *str, char c)
{
    size_t i;

    for (i = 0; str != NULL && str->str != NULL && i < str->str->count; i++) {
        if (str->str->units[i] == (uint32_t)(unsigned char)c)
            return 1;
    }
    return 0;
}

/* An asm operand naming an _Atomic object: its access would not be atomic (D-200). */
static void atomic_operand(struct sema *s, const struct node *op)
{
    if (!is_error(op->a->ety) && (op->a->ety->quals & Q_ATOMIC))
        sunsupported(s, op->file, op->line, "an _Atomic object as an asm operand");
}

/* An __asm__ statement, or one outside a function, which has only its template. */
void asm_stmt(struct sema *s, struct node *n)
{
    struct node *op;

    for (op = n->a; op != NULL; op = op->next) {
        struct node *e = expr(s, op->a);

        op->a = e;
        atomic_operand(s, op);
        if (op->b->str->prefix != SP_NONE || op->b->str->count == 0 ||
            (op->b->str->units[0] != '=' && op->b->str->units[0] != '+')) {
            serr(s, op, "output operand constraint lacks '=' or '+'");
            continue;
        }
        if (!is_error(e->ety) && (!e->lv || !is_modifiable(e->ety)))
            serr(s, op, "asm output operand is not a modifiable lvalue");
    }
    for (op = n->c; op != NULL; op = op->next) {
        if (op->b->str->prefix != SP_NONE ||
            (op->b->str->count != 0 && (op->b->str->units[0] == '=' ||
                                        op->b->str->units[0] == '+'))) {
            serr(s, op, "input operand constraint contains '=' or '+'");
            op->a = expr(s, op->a);
            continue;
        }
        if (constraint_has(op->b, 'm') && !constraint_has(op->b, 'r') &&
            !constraint_has(op->b, 'x') && !constraint_has(op->b, 'g')) {
            op->a = expr(s, op->a);
            if (!is_error(op->a->ety) && !op->a->lv)
                serr(s, op, "memory input operand is not an lvalue");
        } else {
            op->a = rexpr(s, op->a);
        }
        atomic_operand(s, op);
    }
    for (op = n->b; op != NULL && op->str != NULL; op = NULL) {
        if (op->str->prefix != SP_NONE)
            serr(s, op, "asm template is not a plain string literal");
    }
}

/* One label of a run: case, default or a named label (its statement is the run's). */
static void label(struct sema *s, struct node *n)
{
    switch (n->kind) {
    case N_CASE:
        case_label(s, n);
        break;
    case N_DEFAULT:
        if (s->sw == NULL)
            serr(s, n, "'default' label not within a switch statement (C17 6.8.1p2)");
        else if (s->sw->dflt != NULL)
            serr(s, n, "multiple default labels in one switch (C17 6.8.4.2p3)");
        else
            s->sw->dflt = n;
        break;
    default:
        if (n->name->label_fn == s->func && n->name->label != NULL) {
            serr(s, n, "duplicate label '%s' (C17 6.8.1p3)", n->name->name);
        } else {
            n->name->label = n;
            n->name->label_fn = s->func;
        }
        break;
    }
}

static void stmt(struct sema *s, struct node *n)
{
    if (n == NULL || sema_stopped(s))
        return;
    switch (n->kind) {
    case N_BLOCK: {
        struct node *i;

        for (i = n->a; i != NULL && !sema_stopped(s); i = i->next)
            block_item(s, i);
        break;
    }
    case N_EXPR:
        n->a = expr(s, n->a);
        break;
    case N_NULL:
        if (has_other_attr(n->attrs, A_FALLTHROUGH))
            serr(s, n, "only the 'fallthrough' attribute applies to a null statement");
        break;
    case N_IF: {
        struct node *arm;

        n->a = scalar_cond(s, n->a, "the controlling expression of 'if'");
        stmt(s, n->b);
        for (arm = n->d; arm != NULL && !sema_stopped(s); arm = arm->next) {
            arm->a = scalar_cond(s, arm->a, "the controlling expression of 'if'");
            stmt(s, arm->b);
        }
        stmt(s, n->c);
        break;
    }
    case N_SWITCH:
        switch_stmt(s, n);
        break;
    case N_CASE: case N_DEFAULT: case N_LABEL: {
        struct node *l;

        /* a run of labels before one statement (linked by d, cc.h) */
        for (l = n; l != NULL; l = l->d)
            label(s, l);
        stmt(s, n->b);
        break;
    }
    case N_WHILE: case N_DO:
        n->a = scalar_cond(s, n->a, n->kind == N_WHILE ? "the controlling expression of "
                           "'while'" : "the controlling expression of 'do'");
        s->loops++;
        s->breaks++;
        stmt(s, n->b);
        s->loops--;
        s->breaks--;
        break;
    case N_FOR:
        for_stmt(s, n);
        break;
    case N_GOTO:
        n->c = s->gotos;
        s->gotos = n;
        break;
    case N_CONTINUE:
        if (s->loops == 0)
            serr(s, n, "continue statement not within a loop (C17 6.8.6.2p1)");
        break;
    case N_BREAK:
        if (s->breaks == 0)
            serr(s, n, "break statement not within a loop or switch (C17 6.8.6.3p1)");
        break;
    case N_RETURN:
        return_stmt(s, n);
        break;
    case N_ASM:
        asm_stmt(s, n);
        break;
    default:
        block_item(s, n);
        break;
    }
}

/* A block item: a declaration, a tag definition, a static assertion or a statement. */
void block_item(struct sema *s, struct node *n)
{
    switch (n->kind) {
    case N_DECL:
        declaration(s, n, 0);
        break;
    case N_TAGDEF:
        layout_tag(s, n->tag, n->file, n->line);
        break;
    case N_STATIC_ASSERT:
        n->a = static_assertion(s, n->a, n->b, n->file, n->line);
        break;
    case N_FUNCDEF:
        serr(s, n, "function definition inside a block");
        break;
    default:
        stmt(s, n);
        break;
    }
}

/* ------------------------------------------------------------- functions */

/*
 * Whether every file-scope declaration of the function seen so far (d and its priors;
 * every one from the entity's latest at the end of the translation unit) is inline
 * and none extern: then its definition with external linkage is an inline definition
 * (6.7.4p7). A later declaration can still make it an external definition, so the
 * 6.7.4p3 checks are recorded while the body is analysed and reported at the end.
 */
static int inline_definition(const struct decl *d)
{
    const struct decl *p;

    if (d->linkage != L_EXTERNAL)
        return 0;
    for (p = d; p != NULL; p = p->prior) {
        if (!p->is_inline || p->storage == SC_EXTERN)
            return 0;
    }
    return 1;
}

void inline_issue(struct sema *s, const char *file, unsigned line, int what,
                  const char *name)
{
    struct inline_issue *i = salloc(s, sizeof *i);

    if (i == NULL)
        return;
    i->func = s->inline_func;
    i->file = file;
    i->line = line;
    i->what = what;
    i->name = name;
    i->next = NULL;
    if (s->issues_tail == NULL)
        s->issues_tail = &s->issues;
    *s->issues_tail = i;
    s->issues_tail = &i->next;
}

/* At the end of the translation unit: the recorded 6.7.4p3 violations of functions
 * that are still inline definitions, in the order they were found. */
void finish_inline(struct sema *s)
{
    const struct inline_issue *i;

    for (i = s->issues; i != NULL && !sema_stopped(s); i = i->next) {
        const struct decl *e = i->func->entity != NULL ? i->func->entity : i->func;

        if (!inline_definition(e->latest != NULL ? e->latest : i->func))
            continue;
        if (i->what == 0)
            serr_at(s, i->file, i->line, "inline definition of a function with external "
                    "linkage defines the modifiable static object '%s' (C17 6.7.4p3)",
                    i->name);
        else
            serr_at(s, i->file, i->line, "inline definition of a function with external "
                    "linkage refers to '%s', which has internal linkage (C17 6.7.4p3)",
                    i->name);
    }
}

void function_definition(struct sema *s, struct node *n)
{
    struct decl *d = n->decl, *p;
    struct type *ft;
    struct node *g;
    int ok = 1;

    if (d->storage != SC_NONE && d->storage != SC_EXTERN && d->storage != SC_STATIC) {
        serr_decl(s, d, "invalid storage class in the definition of function '%s' "
                  "(C17 6.9.1p4)", d->name->name);
        return;
    }
    ft = d->type;
    if (!is_error(ft) && ft->kind == TY_FUNC) {
        d->deftype = ft; /* the parameters as defined (d->type becomes the composite) */
        if (ft->proto != FN_PROTOTYPE)
            ft->fndef = 1; /* its parameters count against a prototype (6.7.6.3p15) */
    }
    declare(s, d, 1);
    if (is_error(d->type) || d->type->kind != TY_FUNC || is_error(ft) ||
        ft->kind != TY_FUNC)
        return;
    if (d->entity != NULL) {
        if (d->entity->has_def) {
            serr_decl(s, d, "redefinition of '%s'", d->name->name);
            ok = 0;
        } else {
            d->entity->def = d;
        }
        d->entity->has_def = 1;
    }
    d->defined = 1;
    if (!is_void(ft->base) && !is_complete(ft->base)) {
        serr_decl(s, d, "return type of '%s' is the incomplete type '%s' (C17 6.9.1p3)",
                  d->name->name, type_str(s, ft->base));
        ok = 0;
    }
    for (p = ft->params; p != NULL; p = p->next) {
        if (p->name == NULL) {
            serr_decl(s, p, "parameter name omitted in the definition of '%s' (C17 6.9.1p5)",
                      d->name->name);
            ok = 0;
        } else if (!is_error(p->type) && !is_complete(p->type)) {
            serr_decl(s, p, "parameter '%s' has incomplete type '%s' (C17 6.7.6.3p4)",
                      p->name->name, type_str(s, p->type));
            ok = 0;
        }
        p->analysed = 1;
    }
    if (!ok || d->body == NULL)
        return;
    s->func = d;
    s->ret = ft->base;
    s->gotos = NULL;
    s->inline_func = inline_definition(d) ? d : NULL;
    if (d->body->decl != NULL)
        declare(s, d->body->decl, 0); /* __func__ (C17 6.4.2.2) */
    stmt(s, d->body);
    for (g = s->gotos; g != NULL; g = g->c) {
        if (g->name->label_fn != d || g->name->label == NULL)
            serr(s, g, "label '%s' used but not defined (C17 6.8.6.1p1)", g->name->name);
    }
    s->func = NULL;
    s->ret = NULL;
    s->gotos = NULL;
    s->inline_func = NULL;
}
