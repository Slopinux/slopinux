/*
 * Declarations (C17 6.2.2, 6.2.7, 6.7, 6.9, 6.9.2): storage classes and their
 * constraints, linkage, storage duration, redeclarations of the same object or
 * function (compatible types, composite type, one definition), tentative definitions,
 * _Alignas, and the initializer check (sinit.c).
 *
 * Linkage (6.2.2): `static` at file scope gives internal linkage; `extern` (and a
 * function without storage class) takes the linkage of a visible earlier declaration
 * with linkage, else external; an object at file scope without storage class is
 * external; everything else has none. Declarations of the same identifier with
 * linkage denote one entity: the first declaration (decl->entity) records whether a
 * definition was seen, whether it was used, its latest declaration and `etype`, the
 * composite type of all of them, which every new declaration must be compatible with
 * (6.2.7p2). The earlier declaration is found through the parser's scopes (decl->prior
 * in the same scope, decl->hidden visible from an outer one) or, when it is hidden,
 * through ident->ext, the latest declaration with linkage of that name. A
 * declaration's own type becomes the composite only with a visible earlier one
 * (6.2.7p4): `void f(void) { extern int a[3]; } extern int a[];` leaves the second `a`
 * incomplete, while the entity's etype is int[3].
 */

#include <string.h>

#include "sema.h"

/* The alignment requested by _Alignas (6.7.5): the strictest one, 0 if none or only
 * _Alignas(0). -1 after an error. A NULL d asks for nothing. */
int object_align(struct sema *s, struct decl *d, uint64_t *align)
{
    struct node *a;

    *align = 0;
    if (d == NULL)
        return 0;
    for (a = d->align; a != NULL; a = a->next) {
        uint64_t v;

        if (a->type != NULL) {
            if (check_type(s, a->type, a->file, a->line) < 0)
                return -1;
            if (!is_complete(a->type)) {
                serr(s, a, "_Alignas of type '%s', which is not a complete object type "
                     "(C17 6.7.5p3)", type_str(s, a->type));
                return -1;
            }
            v = type_align(a->type);
        } else {
            struct node *e = rexpr(s, a->a);
            struct cint c;

            a->a = e;
            if (is_error(e->ety))
                return -1;
            if (!is_integer(e->ety) || e->cst != CK_INT) {
                serr(s, e, "_Alignas operand is not an integer constant expression "
                     "(C17 6.7.5p3)");
                return -1;
            }
            if (const_int(s, e, "_Alignas operand", &c) < 0)
                return -1;
            if ((is_signed_kind(int_kind(e->ety)) && ci_neg_p(c)) || c.hi != 0 ||
                (c.lo & (c.lo - 1)) != 0 || c.lo > SEMA_MAX_ALIGN) {
                serr(s, e, "requested alignment is not 0 or a power of 2 up to %llu "
                     "(C17 6.7.5p3)", (unsigned long long)SEMA_MAX_ALIGN);
                return -1;
            }
            v = c.lo;
        }
        if (v > *align)
            *align = v;
    }
    return 0;
}

static const char *name_of(const struct decl *d)
{
    return d->name != NULL ? d->name->name : "(anonymous)";
}

static void add_entity(struct sema *s, struct decl *d)
{
    if (s->nentities == s->capentities) {
        size_t cap = s->capentities == 0 ? 64 : s->capentities * 2;
        struct decl **n = salloc(s, cap * sizeof *n);

        if (n == NULL)
            return;
        if (s->nentities != 0)
            memcpy(n, s->entities, s->nentities * sizeof *n);
        s->entities = n;
        s->capentities = cap;
    }
    s->entities[s->nentities++] = d;
}

/* The linkage of a visible earlier declaration with linkage, or L_NONE. */
static int visible_linkage(const struct decl *d)
{
    const struct decl *v = d->hidden;

    if (v != NULL && (v->kind == D_VAR || v->kind == D_FUNC) && v->linkage != L_NONE)
        return v->linkage;
    return L_NONE;
}

/*
 * Whether redeclaration d agrees with the earlier declarations (`earlier` is the
 * composite type of all of them, the entity's etype; e is the entity). For a function defined
 * without a prototype (an identifier list or `()`, d->deftype or e->def) and declared
 * with one, 6.7.6.3p15's rule for a definition (proto_fits_definition) applies in
 * place of the rule for `()` to the definition, and in addition to it to a later
 * prototype, as in GCC; the composite type no longer shows the definition once a
 * prototype has been merged in.
 */
static int redeclaration_ok(const struct decl *d, const struct type *earlier,
                            const struct decl *e)
{
    const struct type *def = d->deftype != NULL ? d->deftype
                             : e->def != NULL ? e->def->deftype : NULL;
    const struct type *other = d->deftype != NULL ? earlier : d->type;

    if (d->kind != D_FUNC || def == NULL || def->proto == FN_PROTOTYPE ||
        is_error(other) || other->kind != TY_FUNC || other->proto != FN_PROTOTYPE)
        return compatible(earlier, d->type);
    if (!proto_fits_definition(other, def))
        return 0;
    /* GCC: a prototype after the definition must also meet the rule for `()` (no
     * `...`); one before it need not (the definition's rule does not mention `...`) */
    if (d->deftype == NULL && !compatible(earlier, d->type))
        return 0;
    /* two prototypes (an earlier one in the composite type, and d) */
    return earlier->proto != FN_PROTOTYPE || d->type->proto != FN_PROTOTYPE ||
           compatible(earlier, d->type);
}

/*
 * Connects d with an earlier declaration of the same entity: kinds, linkage and types
 * must agree; d gets the composite type. 0, or -1 after an error.
 */
static int merge(struct sema *s, struct decl *d, int file_scope)
{
    struct decl *prev = NULL, *e;
    struct type *earlier;
    int visible = 1; /* prev is visible where d is declared (6.2.7p4) */

    if (d->prior != NULL) {
        prev = d->prior;
        if (prev->kind != d->kind) {
            serr_decl(s, d, prev->kind == D_PARAM
                      ? "redeclaration of '%s' with no linkage (C17 6.7p3)"
                      : "'%s' redeclared as a different kind of symbol", name_of(d));
            return -1;
        }
    } else if (d->linkage != L_NONE) {
        if (visible_linkage(d) != L_NONE)
            prev = d->hidden;
        else if (d->name->ext != NULL) {
            prev = d->name->ext;
            visible = 0;
        }
    }
    if (prev == NULL) {
        d->entity = d;
        d->latest = d;
        d->etype = d->ftype = d->type;
        if (d->linkage != L_NONE) {
            d->name->ext = d;
            add_entity(s, d);
        }
        return 0;
    }
    if (prev->kind != d->kind) {
        serr_decl(s, d, "'%s' redeclared as a different kind of symbol", name_of(d));
        return -1;
    }
    if (prev->linkage == L_NONE || d->linkage == L_NONE) {
        serr_decl(s, d, prev->linkage == L_NONE && d->linkage == L_NONE
                  ? "redeclaration of '%s' with no linkage (C17 6.7p3)"
                  : "'%s' declared with and without linkage in the same scope (C17 6.7p3)",
                  name_of(d));
        return -1;
    }
    if (prev->linkage != d->linkage) {
        serr_decl(s, d, d->linkage == L_INTERNAL
                  ? "static declaration of '%s' follows a non-static declaration (C17 6.2.2p7)"
                  : "non-static declaration of '%s' follows a static declaration (C17 6.2.2p7)",
                  name_of(d));
        return -1;
    }
    e = prev->entity != NULL ? prev->entity : prev;
    if (d->kind == D_VAR && !d->thread_local != !e->thread_local) {
        serr_decl(s, d, "'%s' declared %s_Thread_local, unlike its earlier declaration "
                  "(C17 6.7.1p3)", name_of(d), d->thread_local ? "" : "without ");
        return -1;
    }
    earlier = e->etype != NULL ? e->etype : prev->type;
    if (!redeclaration_ok(d, earlier, e)) {
        serr_decl(s, d, "conflicting types for '%s': '%s' and earlier '%s' (C17 6.2.7p2)",
                  name_of(d), type_str(s, d->type), type_str(s, earlier));
        return -1;
    }
    /* d's own type takes in only what a visible earlier declaration says (6.2.7p4) */
    if (visible)
        d->type = composite(s, d->type, prev->type);
    e->etype = composite(s, d->type, earlier);
    d->entity = e;
    if (file_scope) {
        e->latest = d;
        e->ftype = e->etype;
    }
    d->name->ext = d;
    return 0;
}

static int check_storage_specs(struct sema *s, struct decl *d)
{
    int ok = 0;

    if (d->is_inline || d->is_noreturn) {
        serr_decl(s, d, "'%s' declared %s, which only a function may be (C17 6.7.4p2)",
                  name_of(d), d->is_inline ? "inline" : "_Noreturn");
        ok = -1;
    }
    return ok;
}

static void typedef_decl(struct sema *s, struct decl *d)
{
    if (d->thread_local)
        serr_decl(s, d, "_Thread_local in a typedef (C17 6.7.1p2)");
    (void)check_storage_specs(s, d);
    if (d->align != NULL)
        serr_decl(s, d, "_Alignas in a typedef (C17 6.7.5p2)");
    if (d->init != NULL)
        serr_decl(s, d, "typedef '%s' is initialized", name_of(d));
    (void)check_attrs(s, d, AT_TYPEDEF);
    if (d->prior != NULL) {
        if (d->prior->kind != D_TYPEDEF)
            serr_decl(s, d, "'%s' redeclared as a different kind of symbol", name_of(d));
        else if (!is_error(d->type) && !is_error(d->prior->type) &&
                 !same_type(d->prior->type, d->type))
            serr_decl(s, d, "conflicting types for typedef '%s': '%s' and earlier '%s' "
                      "(C17 6.7p3)", name_of(d), type_str(s, d->type),
                      type_str(s, d->prior->type));
    }
}

static void function_decl(struct sema *s, struct decl *d, int file_scope)
{
    if (d->storage == SC_AUTO || d->storage == SC_REGISTER ||
        (!file_scope && d->storage == SC_STATIC)) {
        serr_decl(s, d, "invalid storage class for function '%s' (C17 %s)", name_of(d),
                  file_scope ? "6.9p2" : "6.7.1p7");
        return;
    }
    if (d->thread_local) {
        serr_decl(s, d, "function '%s' declared _Thread_local (C17 6.7.1p4)", name_of(d));
        return;
    }
    if (d->align != NULL) {
        serr_decl(s, d, "_Alignas in the declaration of function '%s' (C17 6.7.5p2)",
                  name_of(d));
        return;
    }
    if (d->init != NULL) {
        serr_decl(s, d, "function '%s' is initialized like a variable", name_of(d));
        return;
    }
    if (check_attrs(s, d, AT_FUNCTION) < 0)
        return;
    if (file_scope && d->name != NULL && strcmp(d->name->name, "main") == 0 &&
        (d->is_inline || d->is_noreturn)) {
        serr_decl(s, d, "'main' declared %s (C17 6.7.4p4: a hosted implementation)",
                  d->is_inline ? "inline" : "_Noreturn");
        return;
    }
    if (d->storage == SC_STATIC)
        d->linkage = L_INTERNAL;
    else
        d->linkage = (unsigned char)(visible_linkage(d) != L_NONE ? visible_linkage(d)
                                                                  : L_EXTERNAL);
    (void)merge(s, d, file_scope);
}

static void object_decl(struct sema *s, struct decl *d, int file_scope)
{
    uint64_t align;
    int ok = 1;

    if (check_storage_specs(s, d) < 0)
        ok = 0;
    if (file_scope) {
        if (d->storage == SC_AUTO || d->storage == SC_REGISTER) {
            serr_decl(s, d, "'%s' declared '%s' at file scope (C17 6.9p2)", name_of(d),
                      d->storage == SC_AUTO ? "auto" : "register");
            return;
        }
        d->linkage = (unsigned char)(d->storage == SC_STATIC ? L_INTERNAL
                     : d->storage == SC_EXTERN && visible_linkage(d) != L_NONE
                     ? visible_linkage(d) : L_EXTERNAL);
        d->duration = d->thread_local ? SD_THREAD : SD_STATIC;
    } else if (d->storage == SC_EXTERN) {
        d->linkage = (unsigned char)(visible_linkage(d) != L_NONE ? visible_linkage(d)
                                                                  : L_EXTERNAL);
        d->duration = d->thread_local ? SD_THREAD : SD_STATIC;
        if (d->init != NULL) {
            serr_decl(s, d, "block-scope 'extern' declaration of '%s' has an initializer "
                      "(C17 6.7.9p5)", name_of(d));
            ok = 0;
        }
    } else if (d->storage == SC_STATIC) {
        d->duration = d->thread_local ? SD_THREAD : SD_STATIC;
        if (s->inline_func != NULL && !(object_quals(d->type) & Q_CONST))
            inline_issue(s, d->file, d->line, 0, name_of(d));
    } else {
        d->duration = SD_AUTO;
        if (d->thread_local) {
            serr_decl(s, d, "_Thread_local '%s' at block scope needs 'static' or 'extern' "
                      "(C17 6.7.1p3)", name_of(d));
            ok = 0;
        }
    }
    /* `extern void v;` declares an object of the incomplete type void (no
     * constraint applies to a declaration with linkage, 6.7p7); a definition can't */
    if (is_void(d->type) && (d->storage != SC_EXTERN || d->init != NULL)) {
        serr_decl(s, d, "variable '%s' declared void", name_of(d));
        return;
    }
    if (d->align != NULL) {
        if (d->storage == SC_REGISTER) {
            serr_decl(s, d, "_Alignas on the register object '%s' (C17 6.7.5p2)", name_of(d));
            ok = 0;
        } else if (object_align(s, d, &align) < 0) {
            ok = 0;
        } else if (align != 0 && align < type_align(d->type)) {
            serr_decl(s, d, "_Alignas cannot reduce the alignment of '%s' (C17 6.7.5p4)",
                      name_of(d));
            ok = 0;
        } else {
            d->oalign = align;
        }
    }
    if (check_attrs(s, d, AT_OBJECT) < 0)
        ok = 0;
    if (!ok)
        return;
    if (merge(s, d, file_scope) < 0)
        return;
    if (d->entity != d && d->align != NULL && d->entity->align != NULL &&
        d->oalign != d->entity->oalign)
        serr_decl(s, d, "'%s' redeclared with a different alignment (C17 6.7.5p7)",
                  name_of(d));
    if (d->init != NULL) {
        if (d->entity->has_def) {
            serr_decl(s, d, "redefinition of '%s'", name_of(d));
            return;
        }
        d->entity->has_def = 1;
        d->defined = 1;
        check_initializer(s, d, d->duration != SD_AUTO);
        /* the initializer may have completed the type */
        d->entity->etype = composite(s, d->type, d->entity->etype);
        if (file_scope)
            d->entity->ftype = d->entity->etype;
    } else if (file_scope && d->storage != SC_EXTERN) {
        d->tentative = 1;
        d->entity->had_tentative = 1;
        if (d->linkage == L_INTERNAL && !is_complete(d->type)) {
            serr_decl(s, d, "tentative definition of '%s' with internal linkage has "
                      "incomplete type '%s' (C17 6.9.2p3)", name_of(d), type_str(s, d->type));
            return;
        }
    } else if (!file_scope && d->storage != SC_EXTERN) {
        d->defined = 1;
    }
    if (d->linkage == L_NONE && !is_complete(d->type)) {
        serr_decl(s, d, "storage size of '%s' is not known: incomplete type '%s' "
                  "(C17 6.7p7)", name_of(d), type_str(s, d->type));
    }
}

/* Analyses the declaration d (any kind but a function definition's own checks). */
void declare(struct sema *s, struct decl *d, int file_scope)
{
    if (d->analysed)
        return;
    d->analysed = 1;
    if (check_type(s, d->type, d->file, d->line) < 0)
        d->type = s->err;
    switch (d->kind) {
    case D_TYPEDEF:
        typedef_decl(s, d);
        break;
    case D_FUNC:
        function_decl(s, d, file_scope);
        break;
    case D_VAR:
        object_decl(s, d, file_scope);
        break;
    default:
        break;
    }
}

/* An N_DECL item: its declarators, or the tag it declares (6.7p2). */
void declaration(struct sema *s, struct node *n, int file_scope)
{
    struct decl *d;

    if (n->decl == NULL) {
        const struct type *t = n->type;

        if (t == NULL || is_error(t))
            return;
        if ((t->kind == TY_STRUCT || t->kind == TY_UNION || t->kind == TY_ENUM) &&
            t->tdef == NULL && (n->tag != NULL ? (t->kind == TY_ENUM || t->tag->name != NULL)
                                               : t->tag->name != NULL))
            return;
        serr(s, n, "declaration does not declare anything (C17 6.7p2)");
        return;
    }
    for (d = n->decl; d != NULL && !sema_stopped(s); d = d->next)
        declare(s, d, file_scope);
}

/* At the end of the translation unit (6.9.2p2, 6.9p3). */
void finish_tentatives(struct sema *s)
{
    size_t i;

    for (i = 0; i < s->nentities && !sema_stopped(s); i++) {
        struct decl *e = s->entities[i], *l = e->latest != NULL ? e->latest : e;

        if (e->kind == D_VAR && e->had_tentative && !e->has_def && !is_error(e->etype)) {
            /* the composite type as of the end of the translation unit, at file scope
             * (6.9.2p2; with what hidden earlier declarations said, as GCC) */
            struct type *f = e->ftype != NULL ? e->ftype : e->etype;

            if (f->kind == TY_ARRAY && !f->alen_known && is_complete(f->base)) {
                struct type *t = array_of(s, f->base, 1);

                if (!is_error(t))
                    t->quals = f->quals;
                if (!compatible(t, e->etype)) {
                    serr_decl(s, l, "type of '%s' completed as '%s' by its tentative "
                              "definition, incompatible with '%s' (C17 6.9.2p2, 6.2.7p2)",
                              name_of(l), type_str(s, t), type_str(s, e->etype));
                    continue;
                }
                e->etype = composite(s, t, e->etype);
                if (l->type->kind == TY_ARRAY && !l->type->alen_known)
                    l->type = t; /* shown completed by --dump-types */
            }
            if (!is_complete(e->etype)) {
                serr_decl(s, l, "storage size of '%s' is not known at the end of the "
                          "translation unit (C17 6.9.2p2)", name_of(l));
                continue;
            }
            e->has_def = 1;
            l->defined = 1;
        }
        if (e->used && e->linkage == L_INTERNAL && !e->has_def)
            serr_decl(s, e, "'%s' has internal linkage and is used but never defined "
                      "(C17 6.9p3)", name_of(e));
    }
}

/* _Static_assert (6.7.10); returns the analysed expression. */
struct node *static_assertion(struct sema *s, struct node *e, struct node *msg,
                              const char *file, unsigned line)
{
    struct cint v;

    (void)file;
    (void)line;
    e = rexpr(s, e);
    if (is_error(e->ety))
        return e;
    if (!is_integer(e->ety) || e->cst != CK_INT) {
        serr(s, e, "expression in static assertion is not an integer constant expression "
             "(C17 6.7.10p3)");
        return e;
    }
    if (const_int(s, e, "static assertion", &v) < 0)
        return e;
    if (ci_zero_p(v)) {
        char text[160];
        size_t i, n = 0;

        for (i = 0; msg != NULL && msg->str != NULL && i < msg->str->count &&
                    n + 5 < sizeof text; i++) {
            uint32_t u = msg->str->units[i];

            if (u >= 0x20 && u < 0x7f && u != '"' && u != '\\') {
                text[n++] = (char)u;
            } else {
                int k = snprintf(text + n, sizeof text - n, "\\x%02lx", (unsigned long)u);

                if (k < 0 || (size_t)k >= sizeof text - n)
                    break;
                n += (size_t)k;
            }
        }
        text[n] = '\0';
        serr(s, e, "static assertion failed: \"%s\"", text);
    }
    return e;
}
