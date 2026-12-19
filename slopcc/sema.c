/*
 * Semantic analysis (Stage 8 #14c, docs/slopcc/README.md §9, D-113): the entry point, the
 * walk over the translation unit, diagnostics and the GCC attributes' placement.
 *
 * The translation unit's items are analysed in source order: N_TAGDEF items lay out
 * the struct, union or enum completed there (the parser puts them before the first
 * declaration that can use the completed type), N_DECL items declare, N_FUNCDEF items
 * define functions, N_STATIC_ASSERT items assert, N_ASM items are an assembler template
 * (a plain string literal). At the end, tentative definitions become definitions
 * (6.9.2p2) and identifiers with internal linkage that were used must have been defined
 * (6.9p3).
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "sema.h"

void serr_at(struct sema *s, const char *file, unsigned line, const char *fmt, ...)
{
    char msg[400];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    pp_error_at(s->pp, file != NULL ? file : s->p->main_file, line, "%s", msg);
}

void serr(struct sema *s, const struct node *at, const char *fmt, ...)
{
    char msg[400];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    pp_error_at(s->pp, at != NULL && at->file != NULL ? at->file : s->p->main_file,
                at != NULL ? at->line : 1, "%s", msg);
}

void serr_decl(struct sema *s, const struct decl *at, const char *fmt, ...)
{
    char msg[400];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    pp_error_at(s->pp, at->file != NULL ? at->file : s->p->main_file, at->line, "%s", msg);
}

void sunsupported(struct sema *s, const char *file, unsigned line, const char *what)
{
    struct tok t;

    memset(&t, 0, sizeof t);
    t.file = file != NULL ? file : s->p->main_file;
    t.line = line;
    pp_unsupported_tok(s->pp, &t, "%s", what);
}

/* Zeroed memory from the translation unit's arena (NULL after the limit). */
void *salloc(struct sema *s, size_t size)
{
    return cc_alloc(s->p, size);
}

/* Whether any error has been reported. */
int sema_errors(const struct sema *s)
{
    return s->pp->errors != 0;
}

/* After a fatal error (the memory limit, too many errors) analysis stops. */
int sema_stopped(const struct sema *s)
{
    return s->pp->fatal;
}

/* A type in words for a diagnostic, at most about 200 characters. */
const char *type_str(struct sema *s, const struct type *t)
{
    struct cc_buf b = { NULL, 0, 0 };

    if (t == NULL)
        return "<error>";
    type_text(s->p, &b, t);
    if (b.data == NULL || buf_putc(s->pp, &b, '\0') < 0)
        return "?";
    if (b.len > 200)
        memcpy(b.data + 196, "...", 4);
    return b.data;
}

static const char *attr_name(int kind)
{
    static const char *const names[] = {
        "noreturn", "noinline", "fallthrough", "format", "packed", "aligned"
    };

    return kind >= 0 && kind <= A_ALIGNED ? names[kind] : "?";
}

/* format(ARCHETYPE, STRING-INDEX, FIRST-TO-CHECK) on a function (GCC). */
static int check_format(struct sema *s, const struct decl *d, struct attr *a)
{
    static const char *const archetypes[] = { "printf", "scanf", "strftime", "strfmon" };
    struct node *x = a->args, *y = x != NULL ? x->next : NULL;
    struct cint vx, vy;
    const struct decl *p;
    unsigned i, nparams = d->type->nparams, ok = 0;

    for (i = 0; i < sizeof archetypes / sizeof archetypes[0]; i++) {
        if (strcmp(a->arch->name, archetypes[i]) == 0)
            ok = 1;
    }
    if (!ok) {
        serr_at(s, a->file, a->line, "'%s' is an unrecognized format function type",
                a->arch->name);
        return -1;
    }
    if (x == NULL || y == NULL)
        return -1;
    x = rexpr(s, x);
    y = rexpr(s, y);
    if (is_error(x->ety) || is_error(y->ety))
        return -1;
    if (const_int(s, x, "format string index", &vx) < 0 ||
        const_int(s, y, "format first-to-check index", &vy) < 0)
        return -1;
    if (ci_neg_p(vx) || vx.hi != 0 || vx.lo < 1 || vx.lo > nparams) {
        serr_at(s, a->file, a->line, "format string argument index is out of range");
        return -1;
    }
    for (p = d->type->params, i = 1; p != NULL && i < vx.lo; p = p->next)
        i++;
    if (p == NULL || !is_pointer(p->type) || !is_char_kind(p->type->base->kind)) {
        serr_at(s, a->file, a->line, "format string argument is not a pointer to a "
                "character type");
        return -1;
    }
    if (ci_neg_p(vy) || vy.hi != 0 ||
        !(vy.lo == 0 || (d->type->variadic && vy.lo == (uint64_t)nparams + 1))) {
        serr_at(s, a->file, a->line, "format first-to-check index must be 0 or the "
                "position of '...'");
        return -1;
    }
    return 0;
}

/*
 * Where each attribute of d may apply (GCC's documentation; owner decision of
 * 2026-12-06): noreturn, noinline and format on functions, aligned on objects and
 * members, packed on members (on tags: layout.c), fallthrough only on a null
 * statement. 0, or -1 after an error.
 */
int check_attrs(struct sema *s, const struct decl *d, int what)
{
    struct attr *a;
    int rc = 0, list;

    /* the attributes in the specifiers and those after the declarator */
    for (list = 0, a = d->attrs; list < 2; list++, a = d->attrs_after)
    for (; a != NULL; a = a->next) {
        int ok;

        switch (a->kind) {
        case A_NORETURN: case A_NOINLINE: ok = what == AT_FUNCTION; break;
        case A_FORMAT: ok = what == AT_FUNCTION; break;
        case A_PACKED: ok = what == AT_MEMBER; break;
        case A_ALIGNED:
            if (what == AT_TYPEDEF || what == AT_FUNCTION || what == AT_PARAM) {
                sunsupported(s, a->file, a->line, "__attribute__((aligned)) on a typedef, "
                             "function or parameter");
                rc = -1;
                continue;
            }
            ok = what == AT_OBJECT || what == AT_MEMBER;
            break;
        default: ok = 0; break;
        }
        if (!ok) {
            serr_at(s, a->file, a->line, "the '%s' attribute does not apply to %s",
                    attr_name(a->kind),
                    what == AT_FUNCTION ? "a function" : what == AT_TYPEDEF ? "a typedef"
                    : what == AT_MEMBER ? "a member" : what == AT_PARAM ? "a parameter"
                    : "an object");
            rc = -1;
            continue;
        }
        if (a->kind == A_FORMAT && check_format(s, d, a) < 0)
            rc = -1;
        if (a->kind == A_ALIGNED && what == AT_OBJECT) {
            struct decl *m = (struct decl *)d;
            uint64_t n = 16;

            if (a->args != NULL) {
                struct node *e = rexpr(s, a->args);
                struct cint v;

                if (is_error(e->ety) || const_int(s, e, "alignment", &v) < 0) {
                    rc = -1;
                    continue;
                }
                if (ci_neg_p(v) || v.hi != 0 || v.lo == 0 || (v.lo & (v.lo - 1)) != 0 ||
                    v.lo > SEMA_MAX_ALIGN) {
                    serr(s, e, "requested alignment is not a positive power of 2 up to %llu",
                         (unsigned long long)SEMA_MAX_ALIGN);
                    rc = -1;
                    continue;
                }
                n = v.lo;
            }
            if (n > m->oalign)
                m->oalign = n;
        }
    }
    return rc;
}

void tag_attrs(struct sema *s, const struct tag *tag)
{
    const struct attr *a;

    for (a = tag->attrs; a != NULL; a = a->next) {
        if (a->kind != A_PACKED && a->kind != A_ALIGNED)
            serr_at(s, a->file, a->line, "the '%s' attribute does not apply to a type",
                    attr_name(a->kind));
    }
}

static int init_types(struct sema *s)
{
    int k;

    for (k = TY_VOID; k <= TY_LDOUBLE; k++) {
        struct type *t = salloc(s, sizeof *t);

        if (t == NULL)
            return -1;
        t->kind = (unsigned char)k;
        t->depth = 1;
        t->checked = 1;
        s->basic[k] = t;
    }
    s->err = salloc(s, sizeof *s->err);
    if (s->err == NULL)
        return -1;
    s->err->kind = TY_ERROR;
    s->err->depth = 1;
    s->err->checked = 1;
    s->size_t_type = s->basic[TY_ULONG];
    s->ptrdiff_type = s->basic[TY_LONG];
    s->void_ptr = pointer_to(s, s->basic[TY_VOID]);
    return 0;
}

/* Analyses the parsed translation unit; *out gets the state for --dump-types. */
int cc_sema(struct parser *p, struct sema **out)
{
    struct sema *s;
    struct node *n;

    *out = NULL;
    if (p->pp->errors != 0)
        return -1;
    s = cc_alloc(p, sizeof *s);
    if (s == NULL)
        return -1;
    s->p = p;
    s->pp = p->pp;
    *out = s;
    if (init_types(s) < 0)
        return -1;
    if (p->va_list_tag != NULL)
        layout_tag(s, p->va_list_tag, "<built-in>", 0);
    for (n = p->top; n != NULL && !sema_stopped(s); n = n->next) {
        switch (n->kind) {
        case N_DECL:
            declaration(s, n, 1);
            break;
        case N_FUNCDEF:
            function_definition(s, n);
            break;
        case N_TAGDEF:
            layout_tag(s, n->tag, n->file, n->line);
            break;
        case N_STATIC_ASSERT:
            n->a = static_assertion(s, n->a, n->b, n->file, n->line);
            break;
        case N_ASM:
            asm_stmt(s, n);
            break;
        default:
            break;
        }
    }
    if (!sema_stopped(s))
        finish_tentatives(s);
    if (!sema_stopped(s))
        finish_inline(s);
    return s->pp->errors != 0 ? -1 : 0;
}
