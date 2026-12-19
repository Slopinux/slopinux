/*
 * Initializers (C17 6.7.9). The initializer of an object is checked against its type
 * and flattened into a list of init_elem: each scalar (or character array from a
 * string literal, or struct or union from an expression of compatible type) with its
 * offset in the object, in the order the initializers appear. Everything not listed
 * is zero.
 *
 * A later initializer overrides earlier ones (6.7.9p19), and those are dropped from
 * the list, so they are never evaluated (the footnote to 6.7.9p23 leaves that open;
 * GCC does not evaluate them either; D-113): an initializer for a subobject drops every
 * earlier element inside it, and a braced list or string, which initializes all of the
 * subobject (6.7.9p19-21), so also zeroes it. Selecting a different member of a union
 * drops what was initialized through the old one (6.7.2.1p16: one member holds a
 * value). Brace elision initializes the members one by one, not the subaggregate. What
 * stays overlapping is an earlier struct or union value around a later element, which
 * the later element overwrites in part (what the value initialized explicitly stays;
 * GCC drops the value; the agent's choice, awaiting the owners, D-113). A braced list or
 * string inside such a value needs its zeroing written out: an element with a NULL
 * expr, the only kind of zero-fill element, which therefore appears only in objects of
 * automatic storage duration. The elements are indexed by their bit range in an AVL
 * tree (struct inode), so each override costs a logarithmic search plus the elements
 * it drops; the tree also holds the member each union was last initialized through.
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
    size_t depth;             /* its nesting level: 0 the object, 1 its members, ... */
    uint64_t index;           /* array: the next element */
    struct decl *member;      /* struct or union: the next member, NULL at the end */
    int unknown;              /* the top array of unknown size */
};

/* A position in the object: byte and bit (0-7) of the byte. */
struct pos {
    uint64_t byte;
    unsigned bit;
};

static const struct pos POS_NONE = { 0, 0 };
static const struct pos POS_END = { UINT64_MAX, 8 }; /* after every position */

/*
 * An element, or the member a union was last initialized through, in the search tree
 * of the initializer: ordered by first bit, then an enclosing range before what it
 * contains, then by creation. The live elements' ranges nest or are disjoint: a
 * struct or union value or a zero-fill around later elements, never two members of
 * one union.
 */
struct inode {
    struct inode *l, *r;
    int height;               /* of the subtree */
    struct inode *tmp;        /* a list of nodes being looked at (collect) */
    struct inode *order;      /* the next element in initializer order */
    struct pos lo, hi;        /* the subobject's bits */
    struct pos maxhi;         /* the largest hi of an element in the subtree */
    uint64_t seq;             /* creation number, from 1 */
    size_t depth;             /* the subobject's nesting level */
    struct init_elem *el;     /* the element; NULL: a union's member */
    const struct decl *member;/* the union's member */
    int dropped;              /* overridden */
};

struct ictx {
    struct sema *s;
    struct decl *d;
    int is_static;
    size_t fbase;             /* the frame stack's height for this initializer */
    struct inode *root;       /* the search tree */
    struct inode *first, **last; /* the elements in order, dropped ones included */
    uint64_t seq;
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

/* Pushes a frame. The stack can move when it grows, here or in the initializer of a
 * compound literal analysed meanwhile (check_initializer is reentered from expr()):
 * a frame pointer kept across push() or the analysis of an expression must be
 * fetched again; frames below the top keep their contents, the arena frees nothing,
 * so a stale pointer reads and writes the old copy, never freed memory. */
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
    f->depth = s->nframes - 1 - c->fbase;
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

/* ------------------------------------------------------------ overriding */

static int pos_cmp(struct pos a, struct pos b)
{
    if (a.byte != b.byte)
        return a.byte < b.byte ? -1 : 1;
    return a.bit < b.bit ? -1 : a.bit > b.bit;
}

static struct pos pos_at(uint64_t byte, unsigned bit)
{
    struct pos p;

    p.byte = byte + bit / 8;
    p.bit = bit % 8;
    return p;
}

/* Whether node n comes before the key (lo, hi, seq) in the tree's order. */
static int node_before(const struct inode *n, struct pos lo, struct pos hi, uint64_t seq)
{
    int c = pos_cmp(n->lo, lo);

    if (c != 0)
        return c < 0;
    c = pos_cmp(n->hi, hi);
    if (c != 0)
        return c > 0;
    return n->seq < seq;
}

static int height(const struct inode *n)
{
    return n != NULL ? n->height : 0;
}

static void node_update(struct inode *n)
{
    struct pos m = n->el != NULL ? n->hi : POS_NONE;
    int hl = height(n->l), hr = height(n->r);

    if (n->l != NULL && pos_cmp(n->l->maxhi, m) > 0)
        m = n->l->maxhi;
    if (n->r != NULL && pos_cmp(n->r->maxhi, m) > 0)
        m = n->r->maxhi;
    n->maxhi = m;
    n->height = 1 + (hl > hr ? hl : hr);
}

static struct inode *rotate_right(struct inode *n)
{
    struct inode *l = n->l;

    n->l = l->r;
    l->r = n;
    node_update(n);
    node_update(l);
    return l;
}

static struct inode *rotate_left(struct inode *n)
{
    struct inode *r = n->r;

    n->r = r->l;
    r->l = n;
    node_update(n);
    node_update(r);
    return r;
}

/* Restores the AVL balance of n, whose subtrees are balanced and differ in height by
 * at most 2. */
static struct inode *balance(struct inode *n)
{
    int d = height(n->l) - height(n->r);

    node_update(n);
    if (d > 1) {
        if (height(n->l->l) < height(n->l->r))
            n->l = rotate_left(n->l);
        return rotate_right(n);
    }
    if (d < -1) {
        if (height(n->r->r) < height(n->r->l))
            n->r = rotate_right(n->r);
        return rotate_left(n);
    }
    return n;
}

/* The tree is an AVL tree: every recursion below is as deep as its height, at most
 * about 1.44 log2 of the number of nodes, whatever order the initializers come in. */
static struct inode *tree_insert(struct inode *t, struct inode *n)
{
    if (t == NULL)
        return n;
    if (node_before(n, t->lo, t->hi, t->seq))
        t->l = tree_insert(t->l, n);
    else
        t->r = tree_insert(t->r, n);
    return balance(t);
}

static struct inode *remove_min(struct inode *t, struct inode **min)
{
    if (t->l == NULL) {
        *min = t;
        return t->r;
    }
    t->l = remove_min(t->l, min);
    return balance(t);
}

static struct inode *tree_remove(struct inode *t, const struct inode *n)
{
    struct inode *l, *r, *m;

    if (t == NULL)
        return NULL;
    if (t != n) {
        if (node_before(n, t->lo, t->hi, t->seq))
            t->l = tree_remove(t->l, n);
        else
            t->r = tree_remove(t->r, n);
        return balance(t);
    }
    l = t->l;
    r = t->r;
    if (r == NULL)
        return l;
    r = remove_min(r, &m);
    m->l = l;
    m->r = r;
    return balance(m);
}

/* Prepends to *list (through ->tmp) the nodes from key (lo1, hi1, seq1) up to, not
 * including, key (lo2, hi2, seq2), so the list is in reverse order. */
static void collect(struct inode *t, struct pos lo1, struct pos hi1, uint64_t seq1,
                    struct pos lo2, struct pos hi2, uint64_t seq2, struct inode **list)
{
    int after_first, before_last;

    if (t == NULL)
        return;
    after_first = !node_before(t, lo1, hi1, seq1);
    before_last = node_before(t, lo2, hi2, seq2);
    if (after_first)
        collect(t->l, lo1, hi1, seq1, lo2, hi2, seq2, list);
    if (after_first && before_last) {
        t->tmp = *list;
        *list = t;
    }
    if (before_last)
        collect(t->r, lo1, hi1, seq1, lo2, hi2, seq2, list);
}

/* The largest hi of an element that begins before lo. */
static struct pos max_hi_before(const struct inode *t, struct pos lo)
{
    struct pos m = POS_NONE;

    while (t != NULL) {
        if (!node_before(t, lo, POS_END, 0)) {
            t = t->l;
            continue;
        }
        if (t->l != NULL && pos_cmp(t->l->maxhi, m) > 0)
            m = t->l->maxhi;
        if (t->el != NULL && pos_cmp(t->hi, m) > 0)
            m = t->hi;
        t = t->r;
    }
    return m;
}

/* Drops the elements inside [lo, hi) at depth el_below or deeper and the union members
 * at depth sel_below or deeper. Returns whether an element encloses the range (and is
 * not equal to it). */
static int clear(struct ictx *c, struct pos lo, struct pos hi, size_t el_below,
                 size_t sel_below)
{
    struct inode *list = NULL, *n;
    int around = pos_cmp(max_hi_before(c->root, lo), hi) >= 0;

    collect(c->root, lo, POS_END, 0, hi, POS_END, 0, &list);
    for (n = list; n != NULL; n = n->tmp) {
        if (pos_cmp(n->hi, hi) > 0) {
            if (n->el != NULL)
                around = 1;
        } else if (n->depth >= (n->el != NULL ? el_below : sel_below)) {
            n->dropped = 1;
            c->root = tree_remove(c->root, n);
        }
    }
    return around;
}

static struct inode *inode_new(struct ictx *c, struct pos lo, struct pos hi, size_t depth)
{
    struct inode *n = salloc(c->s, sizeof *n);

    if (n == NULL)
        return NULL;
    memset(n, 0, sizeof *n);
    n->lo = lo;
    n->hi = hi;
    n->seq = ++c->seq;
    n->depth = depth;
    n->height = 1;
    return n;
}

/* The bits of subobject t. */
static int target_range(const struct target *t, struct pos *lo, struct pos *hi)
{
    uint64_t size;

    if (t->member != NULL && t->member->bitfield) {
        *lo = pos_at(t->offset, t->member->bit);
        *hi = pos_at(t->offset, t->member->bit + t->member->bwidth);
        return 0;
    }
    *lo = pos_at(t->offset, 0);
    if (t->type->kind == TY_ARRAY && !t->type->alen_known) {
        *hi = POS_END; /* the object itself, of unknown size: the first initializer */
        return 0;
    }
    if (type_size(t->type, &size) < 0)
        return -1;
    *hi = pos_at(t->offset + size, 0);
    return 0;
}

/* Appends the element (e NULL: a zero-fill) for subobject t to the list and the index. */
static void append(struct ictx *c, const struct target *t, struct node *e, struct pos lo,
                   struct pos hi)
{
    struct init_elem *el = salloc(c->s, sizeof *el);
    struct inode *n = inode_new(c, lo, hi, c->s->nframes - c->fbase);

    if (el == NULL || n == NULL)
        return;
    memset(el, 0, sizeof *el);
    el->offset = t->offset;
    el->type = t->type;
    el->expr = e;
    if (t->member != NULL && t->member->bitfield) {
        el->bit = t->member->bit;
        el->width = t->member->bwidth;
    }
    n->el = el;
    node_update(n);
    c->root = tree_insert(c->root, n);
    *c->last = n;
    c->last = &n->order;
}

/*
 * Subobject t, the target of the top frame, is initialized: earlier initializers for
 * it and inside it are overridden, also an enclosing value of the same size (which t
 * now covers entirely); the members selected in the unions around t stay. whole: by a
 * braced list or string, which zeroes what it does not initialize; inside an earlier
 * struct or union value that zeroing is an element of its own. Returns the range in
 * *lo, *hi.
 */
static int override(struct ictx *c, const struct target *t, int whole, struct pos *lo,
                    struct pos *hi)
{
    if (target_range(t, lo, hi) < 0)
        return -1;
    if (clear(c, *lo, *hi, 0, c->s->nframes - c->fbase) && whole)
        append(c, t, NULL, *lo, *hi);
    return 0;
}

/* The union of frame f is initialized through f->member: if it was through another
 * member before, what that initialized is dropped. */
static void select_member(struct ictx *c, const struct init_frame *f)
{
    struct inode *list = NULL, *n;
    struct pos lo = pos_at(f->offset, 0), hi;
    uint64_t size;

    if (type_size(f->type, &size) < 0)
        return;
    hi = pos_at(f->offset + size, 0);
    /* the nodes of exactly this range: the union, enclosing objects of its size and
     * members of its size, a few */
    collect(c->root, lo, hi, 0, lo, hi, UINT64_MAX, &list);
    for (n = list; n != NULL && !(n->el == NULL && n->depth == f->depth); n = n->tmp)
        ;
    if (n == NULL) {
        n = inode_new(c, lo, hi, f->depth);
        if (n == NULL)
            return;
        n->member = f->member;
        node_update(n);
        c->root = tree_insert(c->root, n);
    } else if (n->member != f->member) {
        clear(c, lo, hi, f->depth + 1, f->depth + 1);
        n->member = f->member;
    }
}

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
    if (f->type->kind == TY_UNION)
        select_member(c, f);
    t->type = f->member->type;
    t->offset = f->offset + f->member->offset;
    t->member = f->member;
    return 0;
}

/* Subobject t is initialized from e: an element replacing what it overrides. */
static void add_elem(struct ictx *c, const struct target *t, struct node *e, int whole)
{
    struct pos lo, hi;

    if (override(c, t, whole, &lo, &hi) == 0)
        append(c, t, e, lo, hi);
}

/* Whether string literal e can initialize an array with element type elem. */
static int string_fits_kind(const struct node *e, const struct type *elem)
{
    if (e->kind != N_STRING || !is_integer(elem) || (elem->quals & Q_ATOMIC))
        return 0; /* an atomic type is no character type (6.2.5p27) */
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
    add_elem(c, t, e, 1);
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
    add_elem(c, t, e, 0);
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
    add_elem(c, t, e, 0);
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
                if (f->type->kind == TY_UNION)
                    select_member(c, f);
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

            /* the expression may hold a compound literal, whose initializer pushes
             * frames above this one and can move the stack (push): fetch f again */
            f = &s->frames[s->nframes - 1];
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
    struct pos lo, hi;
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
    if (override(c, t, 1, &lo, &hi) < 0)
        return;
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
    struct init_elem *head = NULL, **tail = &head;
    struct inode *n;
    int errors = s->pp->errors;

    if (init == NULL || is_error(type))
        return;
    memset(&c, 0, sizeof c);
    c.s = s;
    c.d = d;
    c.is_static = is_static;
    c.fbase = s->nframes;
    c.last = &c.first;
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
            serr(s, init, "cannot initialize an array of '%s' from a string literal%s "
                 "(C17 6.7.9p14-15)", type_str(s, type->base),
                 (type->base->quals & Q_ATOMIC) ? "" : " with this prefix");
        } else if (type->kind == TY_ARRAY) {
            serr(s, init, "array initialized from an expression that is not a string literal "
                 "or a braced list (C17 6.7.9p16)");
        } else if (is_struct_union(type)) {
            record_init(&c, &t, init);
        } else {
            scalar_init(&c, &t, init);
        }
    }
    for (n = c.first; n != NULL; n = n->order) {
        if (!n->dropped) {
            *tail = n->el;
            tail = &n->el->next;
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
                for (e = head; e != NULL; e = e->next) {
                    if (e->type == type)
                        e->type = n; /* a string for the whole array */
                }
            } else {
                serr_decl(s, d, "initialized array is too large");
            }
        }
    }
    d->elems = head;
}
