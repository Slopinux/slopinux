/*
 * Initializers (C17 6.7.9). The initializer of an object is checked against its type
 * and flattened into a list of init_elem: each scalar (or character array from a
 * string literal, or struct or union from an expression of compatible type) with its
 * offset in the object, in the order the initializers appear; a later element for the
 * same subobject overrides an earlier one (6.7.9p19). Everything not listed is zero.
 *
 * The current object (6.7.9p17-21) is a stack of frames, one per aggregate level:
 * the braced list's own object at the bottom, then the subaggregates entered by brace
 * elision or by designators. An initializer that is not braced and not a string for a
 * character array or an expression of the subobject's struct or union type goes into
 * the subobject's first scalar, pushing frames; when a frame has no subobject left it
 * is popped and its parent moves on. A designator restarts from the braced list's
 * object. The stack is one array shared by the nested braced lists, so its size is
 * bounded by the aggregate nesting depth (CC_MAX_TREE_DEPTH) plus the list nesting.
 *
 * Unnamed bit-fields take no initializer (6.7.9p9); anonymous struct and union
 * members are initialized like named ones (as GCC does); a flexible array member is
 * not initialized (6.7.2.1p18: it is ignored), so an initializer for it is an excess
 * element. For an object with static or thread storage duration every scalar must be
 * a constant expression of a form 6.6p7 allows (sconst.c).
 */

#include <string.h>

#include "sema.h"

struct init_frame {
    struct type *type;        /* the aggregate at this level */
    uint64_t offset;          /* its offset in the object */
    uint64_t index;           /* array: the next element */
    struct decl *member;      /* struct or union: the next member, NULL at the end */
    int unknown;              /* the top array of unknown size */
};

struct ictx {
    struct sema *s;
    struct decl *d;
    int is_static;
    struct init_elem *head, **tail;
    uint64_t top_len;         /* elements of an array of unknown size so far */
};

/* The members that take initializers: named members and anonymous struct or union
 * members; not unnamed bit-fields, static assertions or a flexible array member. */
static struct decl *next_member(struct decl *m)
{
    for (; m != NULL; m = m->next) {
        if (m->kind != D_MEMBER)
            continue;
        if (m->name == NULL && m->bitfield)
            continue;
        if (m->type->kind == TY_ARRAY && !m->type->alen_known)
            return NULL;
        return m;
    }
    return NULL;
}

static int push(struct ictx *c, struct type *t, uint64_t offset, int unknown)
{
    struct sema *s = c->s;
    struct init_frame *f;

    /* doubled when full, reused by every initializer: the arena frees nothing */
    if (s->nframes == s->capframes) {
        size_t cap = s->capframes == 0 ? 16 : s->capframes * 2;
        struct init_frame *n = salloc(s, cap * sizeof *n);

        if (n == NULL)
            return -1;
        if (s->nframes != 0)
            memcpy(n, s->frames, s->nframes * sizeof *n);
        s->frames = n;
        s->capframes = cap;
    }
    f = &s->frames[s->nframes++];
    memset(f, 0, sizeof *f);
    f->type = t;
    f->offset = offset;
    f->unknown = unknown;
    if (is_struct_union(t))
        f->member = next_member(t->tag->members);
    return 0;
}

static int frame_has_next(const struct ictx *c, const struct init_frame *f)
{
    (void)c;
    if (f->type->kind == TY_ARRAY)
        return f->unknown || f->index < f->type->alen;
    return f->member != NULL;
}

static void frame_advance(struct init_frame *f)
{
    if (f->type->kind == TY_ARRAY)
        f->index++;
    else if (f->member == NULL)
        return;
    else if (f->type->kind == TY_UNION)
        f->member = NULL;
    else
        f->member = next_member(f->member->next);
}

/* The subobject at a frame's position. */
struct target {
    struct type *type;
    uint64_t offset;
    const struct decl *member; /* bit-fields */
};

static int frame_target(struct ictx *c, struct init_frame *f, struct target *t,
                        const struct node *at)
{
    if (f->type->kind == TY_ARRAY) {
        uint64_t esize;

        if (type_size(f->type->base, &esize) < 0)
            return -1;
        if (esize != 0 && f->index > (SEMA_MAX_OBJECT - f->offset) / esize) {
            serr(c->s, at, "initialized array is too large");
            return -1;
        }
        t->type = f->type->base;
        t->offset = f->offset + f->index * esize;
        t->member = NULL;
        if (f->unknown && f->index + 1 > c->top_len)
            c->top_len = f->index + 1;
        return 0;
    }
    t->type = f->member->type;
    t->offset = f->offset + f->member->offset;
    t->member = f->member;
    return 0;
}

static void add_elem(struct ictx *c, const struct target *t, struct node *e)
{
    struct init_elem *el = salloc(c->s, sizeof *el);

    if (el == NULL)
        return;
    el->offset = t->offset;
    el->type = t->type;
    el->expr = e;
    if (t->member != NULL && t->member->bitfield) {
        el->bit = t->member->bit;
        el->width = t->member->bwidth;
    }
    *c->tail = el;
    c->tail = &el->next;
}

/* Whether string literal e can initialize an array with element type elem. */
static int string_fits_kind(const struct node *e, const struct type *elem)
{
    if (e->kind != N_STRING || !is_integer(elem))
        return 0;
    switch (e->str->prefix) {
    case SP_NONE: case SP_U8: return is_char_kind(elem->kind);
    case SP_L: return int_kind(elem) == TY_INT;            /* wchar_t */
    case SP_U16: return int_kind(elem) == TY_USHORT;       /* char16_t */
    default: return int_kind(elem) == TY_UINT;             /* char32_t */
    }
}

static int is_string_init(const struct type *t, const struct node *e)
{
    return t->kind == TY_ARRAY && e->kind == N_STRING && string_fits_kind(e, t->base);
}

/* A character array from a string literal (6.7.9p14-15). */
static void string_init(struct ictx *c, struct target *t, struct node *e, int top)
{
    uint64_t count = e->str->count;

    e = expr(c->s, e);
    if (!t->type->alen_known) {
        if (top)
            c->top_len = count + 1;
    } else if (count > t->type->alen) {
        serr(c->s, e, "initializer-string for an array of %llu elements is too long "
             "(C17 6.7.9p2)", (unsigned long long)t->type->alen);
        return;
    }
    add_elem(c, t, e);
}

static void scalar_init(struct ictx *c, struct target *t, struct node *e)
{
    e = assign_conv(c->s, e, t->type, "initializing", e);
    if (is_error(e->ety))
        return;
    /* a bit-field has the range of its width (6.7.2.1p10), which the conversion to its
     * declared type did not check (6.3.1.4p1; _Bool has none, 6.3.1.2) */
    if (t->member != NULL && t->member->bitfield && e->kind == N_CONV &&
        e->cerr == CE_NONE && int_kind(t->type) != TY_BOOL && is_floating(e->a->ety))
        e->cerr = (unsigned char)float_range(c->s, e->a, t->member->bwidth,
                                             is_signed_kind(int_kind(t->type)));
    if (c->is_static && !static_init_ok(c->s, e, t->type))
        return;
    add_elem(c, t, e);
}

static void record_init(struct ictx *c, struct target *t, struct node *e)
{
    e = assign_conv(c->s, e, t->type, "initializing", e);
    if (is_error(e->ety))
        return;
    if (c->is_static) {
        serr(c->s, e, "initializer element is not a constant expression (C17 6.7.9p4)");
        return;
    }
    add_elem(c, t, e);
}

static void braced(struct ictx *c, struct node *list, struct target *t, int top);

/*
 * Initializes the subobject t from e (not a braced list), entering subaggregates by
 * brace elision. Frames pushed for that stay on the stack.
 */
static void elide(struct ictx *c, struct target *t, struct node *e)
{
    struct sema *s = c->s;

    e = expr(s, e);
    for (;;) {
        struct init_frame *f;

        if (is_error(t->type) || is_error(e->ety))
            return;
        if (is_scalar(t->type)) {
            scalar_init(c, t, e);
            return;
        }
        if (is_string_init(t->type, e)) {
            string_init(c, t, e, 0);
            return;
        }
        if (is_struct_union(t->type) && compatible_unqual(t->type, e->ety)) {
            record_init(c, t, e);
            return;
        }
        if (t->type->kind != TY_ARRAY && !is_struct_union(t->type)) {
            serr(s, e, "cannot initialize an object of type '%s'", type_str(s, t->type));
            return;
        }
        if (push(c, t->type, t->offset, 0) < 0)
            return;
        f = &s->frames[s->nframes - 1];
        if (!frame_has_next(c, f)) {
            serr(s, e, "initializer for '%s', which has no member to initialize",
                 type_str(s, t->type));
            return;
        }
        if (frame_target(c, f, t, e) < 0)
            return;
    }
}

static void init_target(struct ictx *c, struct target *t, struct node *x)
{
    if (x->kind == N_INIT_LIST)
        braced(c, x, t, 0);
    else
        elide(c, t, x);
}

/* Applies the designators of an item from frame `base`; leaves the designated
 * subobject in *t, its frame on top. -1 after an error. */
static int designate(struct ictx *c, size_t base, struct node *d, struct target *t)
{
    struct sema *s = c->s;

    s->nframes = base + 1;
    for (; d != NULL; d = d->next) {
        struct init_frame *f = &s->frames[s->nframes - 1];

        if (d->name != NULL) {
            struct decl *m;

            if (!is_struct_union(f->type)) {
                serr(s, d, "member designator '.%s' for an object of type '%s', not a struct "
                     "or union (C17 6.7.9p7)", d->name->name, type_str(s, f->type));
                return -1;
            }
            /* the tag's sorted index (layout.c): a member of an anonymous member is
             * reached through it, one frame per anonymous level */
            for (;;) {
                const struct member_ref *r = find_member(f->type->tag, d->name);

                if (r == NULL) {
                    serr(s, d, "'%s' has no member named '%s' (C17 6.7.9p7)",
                         type_str(s, f->type), d->name->name);
                    return -1;
                }
                if (r->via == NULL) {
                    m = r->member;
                    break;
                }
                m = r->via;
                f->member = m;
                if (push(c, m->type, f->offset + m->offset, 0) < 0)
                    return -1;
                f = &s->frames[s->nframes - 1];
            }
            if (m->type->kind == TY_ARRAY && !m->type->alen_known) {
                serr(s, d, "the flexible array member '%s' takes no initializer "
                     "(C17 6.7.2.1p18)", d->name->name);
                return -1;
            }
            f->member = m;
        } else {
            struct node *i = rexpr(s, d->a);
            struct cint v;

            d->a = i;
            if (is_error(i->ety))
                return -1;
            if (f->type->kind != TY_ARRAY) {
                serr(s, d, "array designator for an object of type '%s', not an array "
                     "(C17 6.7.9p6)", type_str(s, f->type));
                return -1;
            }
            if (!is_integer(i->ety) || i->cst != CK_INT) {
                serr(s, i, "array designator is not an integer constant expression "
                     "(C17 6.7.9p6)");
                return -1;
            }
            if (const_int(s, i, "array designator", &v) < 0)
                return -1;
            if ((is_signed_kind(int_kind(i->ety)) && ci_neg_p(v)) || v.hi != 0 ||
                (f->type->alen_known && v.lo >= f->type->alen) ||
                v.lo > SEMA_MAX_OBJECT) {
                serr(s, i, "array designator index is out of the array's bounds "
                     "(C17 6.7.9p6)");
                return -1;
            }
            f->index = v.lo;
        }
        if (frame_target(c, f, t, d) < 0)
            return -1;
        if (d->next != NULL) {
            if (t->type->kind != TY_ARRAY && !is_struct_union(t->type)) {
                serr(s, d->next, "designator for a member of '%s', which is not an aggregate",
                     type_str(s, t->type));
                return -1;
            }
            if (push(c, t->type, t->offset, 0) < 0)
                return -1;
        }
    }
    return 0;
}

/* A braced initializer list for the subobject t (6.7.9p17-20). */
static void braced(struct ictx *c, struct node *list, struct target *t, int top)
{
    struct sema *s = c->s;
    struct node *item;
    size_t base = s->nframes;

    if (is_error(t->type))
        return;
    if (is_scalar(t->type)) {
        item = list->a;
        if (item->a != NULL) {
            serr(s, item, "designator in the initializer of a scalar (C17 6.7.9p6-7)");
            return;
        }
        if (item->b->kind == N_INIT_LIST) {
            serr(s, item->b, "braces around a scalar initializer (C17 6.7.9p11)");
            return;
        }
        if (item->next != NULL) {
            serr(s, item->next, "excess elements in a scalar initializer (C17 6.7.9p2)");
            return;
        }
        scalar_init(c, t, expr(s, item->b));
        return;
    }
    if (t->type->kind == TY_ARRAY && list->a != NULL && list->a->next == NULL &&
        list->a->a == NULL && is_string_init(t->type, list->a->b)) {
        string_init(c, t, list->a->b, top);
        return;
    }
    if (t->type->kind != TY_ARRAY && !is_struct_union(t->type)) {
        serr(s, list, "braced initializer for an object of type '%s'", type_str(s, t->type));
        return;
    }
    if (push(c, t->type, t->offset, top && !t->type->alen_known) < 0)
        return;
    for (item = list->a; item != NULL && !sema_stopped(s); item = item->next) {
        struct target sub;

        if (item->a != NULL) {
            if (designate(c, base, item->a, &sub) < 0)
                break;
        } else {
            struct init_frame *f = &s->frames[s->nframes - 1];

            while (!frame_has_next(c, f) && s->nframes > base + 1) {
                s->nframes--;
                f = &s->frames[s->nframes - 1];
                frame_advance(f);
            }
            if (!frame_has_next(c, f)) {
                serr(s, item, "excess elements in the initializer of '%s' (C17 6.7.9p2)",
                     type_str(s, t->type));
                break;
            }
            if (frame_target(c, f, &sub, item) < 0)
                break;
        }
        /* Frames below the top point at the subobject that the frame above them is
         * filling; the top frame's position held the target. Elision pushes frames for
         * the subaggregates it enters, and their top held the scalar it initialized. */
        init_target(c, &sub, item->b);
        frame_advance(&s->frames[s->nframes - 1]);
    }
    s->nframes = base;
}

/*
 * Checks d->init against d->type and sets d->elems; an array of unknown size gets its
 * length from the initializer. is_static: the object has static or thread storage
 * duration, so every element must be a constant expression.
 */
void check_initializer(struct sema *s, struct decl *d, int is_static)
{
    struct ictx c;
    struct target t;
    struct node *init = d->init;
    struct type *type = d->type;
    int errors = s->pp->errors;

    if (init == NULL || is_error(type))
        return;
    memset(&c, 0, sizeof c);
    c.s = s;
    c.d = d;
    c.is_static = is_static;
    c.tail = &c.head;
    t.type = type;
    t.offset = 0;
    t.member = NULL;
    if (type->kind == TY_FUNC || (!is_complete(type) &&
                                  !(type->kind == TY_ARRAY && !type->alen_known))) {
        serr_decl(s, d, "'%s' has an initializer but %s type '%s' (C17 6.7.9p3)",
                  d->name != NULL ? d->name->name : "compound literal",
                  type->kind == TY_FUNC ? "function" : "incomplete", type_str(s, type));
        return;
    }
    if (init->kind == N_INIT_LIST) {
        size_t base = s->nframes;

        braced(&c, init, &t, 1);
        s->nframes = base;
    } else {
        init = expr(s, init);
        d->init = init;
        if (is_error(init->ety)) {
            ;
        } else if (is_string_init(type, init)) {
            string_init(&c, &t, init, 1);
        } else if (type->kind == TY_ARRAY && init->kind == N_STRING) {
            serr(s, init, "cannot initialize an array of '%s' from a string literal with this "
                 "prefix (C17 6.7.9p14-15)", type_str(s, type->base));
        } else if (type->kind == TY_ARRAY) {
            serr(s, init, "array initialized from an expression that is not a string literal "
                 "or a braced list (C17 6.7.9p16)");
        } else if (is_struct_union(type)) {
            record_init(&c, &t, init);
        } else {
            scalar_init(&c, &t, init);
        }
    }
    if (type->kind == TY_ARRAY && !type->alen_known) {
        if (c.top_len == 0) {
            if (s->pp->errors == errors)
                serr_decl(s, d, "array of unknown size with an empty initializer");
        } else {
            uint64_t esize;

            if (type_size(type->base, &esize) == 0 &&
                (esize == 0 || c.top_len <= SEMA_MAX_OBJECT / esize)) {
                struct type *n = array_of(s, type->base, c.top_len);

                struct init_elem *e;

                if (!is_error(n))
                    n->quals = type->quals;
                d->type = n;
                for (e = c.head; e != NULL; e = e->next) {
                    if (e->type == type)
                        e->type = n; /* a string for the whole array */
                }
            } else {
                serr_decl(s, d, "initialized array is too large");
            }
        }
    }
    d->elems = c.head;
}
