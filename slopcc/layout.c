/*
 * Struct, union and enum layout (C17 6.7.2.1-6.7.2.2; x86-64 System V ABI 3.1.2,
 * "Aggregates and Unions" and "Bit-Fields"), computed when the definition completes
 * (the N_TAGDEF item), so the member types are already laid out and nothing here
 * recurses into other tags.
 *
 * Members are placed in declaration order at the next offset aligned to their
 * alignment; a union's members all start at 0. A bit-field of declared type T is put
 * at the next free bit unless it would cross a boundary of T's alignment, then at the
 * next such boundary; a zero-width bit-field moves to the next boundary of its type.
 * Named bit-fields contribute their type's alignment to the struct, unnamed ones do
 * not (ABI). A flexible array member is placed at its element alignment and does not
 * count in the size. The size is rounded up to the alignment.
 *
 * GCC attributes (owner decision of 2026-12-06): `packed` on a struct or union gives
 * its members alignment 1 and packs bit-fields at bit granularity, on a member it does
 * so for that member; `aligned(N)` (N a power of two, default 16) raises the alignment
 * of a member or of the struct or union; _Alignas raises a member's alignment and may
 * not lower it (C17 6.7.5p4).
 *
 * Every member reachable by name, through anonymous struct and union members too, is
 * put in tag->index sorted by identifier, so a member access is a binary search and a
 * duplicate name is found here.
 */

#include <string.h>

#include "sema.h"

/* An attribute's alignment: 0 if none, else N (16 without an argument). */
static int attr_align(struct sema *s, const struct attr *a, uint64_t *align)
{
    *align = 0;
    for (; a != NULL; a = a->next) {
        struct cint v;
        uint64_t n = 16;

        if (a->kind != A_ALIGNED)
            continue;
        if (a->args != NULL) {
            struct node *e = rexpr(s, a->args);

            if (is_error(e->ety))
                return -1;
            if (!is_integer(e->ety) || e->cst != CK_INT) {
                serr(s, e, "requested alignment is not an integer constant");
                return -1;
            }
            if (const_int(s, e, "alignment", &v) < 0)
                return -1;
            if (ci_neg_p(v) || v.hi != 0 || v.lo == 0 || (v.lo & (v.lo - 1)) != 0 ||
                v.lo > SEMA_MAX_ALIGN) {
                serr(s, e, "requested alignment is not a positive power of 2 up to %llu",
                     (unsigned long long)SEMA_MAX_ALIGN);
                return -1;
            }
            n = v.lo;
        }
        if (n > *align)
            *align = n;
    }
    return 0;
}

/* Whether no member follows m (a static assertion is not a member, 6.7.2.1p1). */
static int last_member(const struct decl *m)
{
    for (m = m->next; m != NULL; m = m->next) {
        if (m->kind == D_MEMBER)
            return 0;
    }
    return 1;
}

/* The element type of a (multidimensional) array, else t. */
static const struct type *elem_type(const struct type *t)
{
    while (t->kind == TY_ARRAY)
        t = t->base;
    return t;
}

static int has_attr(const struct attr *a, int kind)
{
    for (; a != NULL; a = a->next) {
        if (a->kind == kind)
            return 1;
    }
    return 0;
}

static uint64_t round_up(uint64_t v, uint64_t align, int *overflow)
{
    uint64_t r = v % align;

    if (r == 0)
        return v;
    if (v > SEMA_MAX_OBJECT - (align - r)) {
        *overflow = 1;
        return v;
    }
    return v + (align - r);
}

/* The width of a bit-field: an integer constant expression from 0 to the width of
 * its type (C17 6.7.2.1p4). -1 after an error. */
static int bit_width(struct sema *s, struct decl *m, unsigned type_bits, unsigned *width)
{
    struct node *e = rexpr(s, m->width);
    struct cint v;

    if (is_error(e->ety))
        return -1;
    if (!is_integer(e->ety) || e->cst != CK_INT) {
        serr(s, e, "bit-field width is not an integer constant expression");
        return -1;
    }
    if (const_int(s, e, "bit-field width", &v) < 0)
        return -1;
    if (is_signed_kind(int_kind(e->ety)) && ci_neg_p(v)) {
        serr(s, e, "negative width of bit-field%s%s%s", m->name ? " '" : "",
             m->name ? m->name->name : "", m->name ? "'" : "");
        return -1;
    }
    if (v.hi != 0 || v.lo > type_bits) {
        serr(s, e, "width of bit-field exceeds the width of its type (%u bit%s)", type_bits,
             type_bits == 1 ? "" : "s");
        return -1;
    }
    if (v.lo == 0 && m->name != NULL) {
        serr(s, e, "zero width for bit-field '%s' (C17 6.7.2.1p4)", m->name->name);
        return -1;
    }
    *width = (unsigned)v.lo;
    return 0;
}

/* ------------------------------------------------------------- the index */

/* Merge sort of member references by identifier serial; stable. */
static void sort_refs(struct member_ref *a, struct member_ref *tmp, unsigned n)
{
    unsigned width, i;

    for (width = 1; width < n; width *= 2) {
        for (i = 0; i < n; i += 2 * width) {
            unsigned lo = i, mid = i + width < n ? i + width : n;
            unsigned hi = i + 2 * width < n ? i + 2 * width : n, l = lo, r = mid, k = lo;

            while (l < mid && r < hi)
                tmp[k++] = a[r].name->serial < a[l].name->serial ? a[r++] : a[l++];
            while (l < mid)
                tmp[k++] = a[l++];
            while (r < hi)
                tmp[k++] = a[r++];
        }
        memcpy(a, tmp, (size_t)n * sizeof *a);
    }
}

static int build_index(struct sema *s, struct tag *tag)
{
    struct decl *m;
    unsigned n = 0, k = 0, i;
    struct member_ref *refs, *tmp;

    for (m = tag->members; m != NULL; m = m->next) {
        if (m->kind != D_MEMBER)
            continue;
        if (m->name != NULL)
            n++;
        else if (is_struct_union(m->type) && !m->bitfield && m->type->tag->complete)
            n += m->type->tag->nindex;
        if (n > 4u * CC_MAX_MEMBERS * CC_MAX_TREE_DEPTH) {
            serr_at(s, tag->def_file, tag->def_line, "too many members");
            return -1;
        }
    }
    if (n == 0)
        return 0;
    refs = salloc(s, (size_t)n * sizeof *refs);
    tmp = salloc(s, (size_t)n * sizeof *tmp);
    if (refs == NULL || tmp == NULL)
        return -1;
    for (m = tag->members; m != NULL; m = m->next) {
        if (m->kind != D_MEMBER)
            continue;
        if (m->name != NULL) {
            refs[k].name = m->name;
            refs[k].member = m;
            refs[k].quals = 0;
            refs[k].offset = m->offset;
            refs[k].via = NULL;
            k++;
        } else if (is_struct_union(m->type) && !m->bitfield && m->type->tag->complete) {
            const struct tag *in = m->type->tag;

            for (i = 0; i < in->nindex; i++) {
                refs[k] = in->index[i];
                refs[k].quals |= m->type->quals;
                refs[k].offset += m->offset;
                refs[k].via = m;
                k++;
            }
        }
    }
    sort_refs(refs, tmp, n);
    for (i = 1; i < n; i++) {
        if (refs[i].name == refs[i - 1].name) {
            const struct decl *d = refs[i - 1].member->line > refs[i].member->line ||
                                   (refs[i - 1].member->line == refs[i].member->line &&
                                    refs[i - 1].member > refs[i].member)
                                   ? refs[i - 1].member : refs[i].member;

            serr_decl(s, d, "duplicate member '%s'", refs[i].name->name);
            return -1;
        }
    }
    tag->index = refs;
    tag->nindex = n;
    return 0;
}

const struct member_ref *find_member(const struct tag *tag, const struct ident *name)
{
    unsigned lo = 0, hi = tag->nindex;

    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        const struct member_ref *r = &tag->index[mid];

        if (r->name == name)
            return r;
        if (r->name->serial < name->serial)
            lo = mid + 1;
        else
            hi = mid;
    }
    return NULL;
}

/* ------------------------------------------------------- struct and union */

struct pos {
    uint64_t bytes;   /* whole bytes used */
    unsigned bits;    /* plus bits in the next byte (0-7) */
};

static int is_bitfield_type(const struct type *t)
{
    int k;

    if (t->kind == TY_ENUM || !is_integer(t))
        return 0;
    k = t->kind;
    return k == TY_BOOL || k == TY_INT || k == TY_UINT;
}

static int place_bitfield(struct sema *s, struct tag *tag, struct decl *m, struct pos *p,
                          uint64_t *align, int packed)
{
    unsigned type_bits = m->type->kind == TY_BOOL ? 1 : kind_width(m->type->kind);
    uint64_t talign = type_align(m->type), unit_bits = talign * 8;
    unsigned width;
    int overflow = 0;

    m->bitfield = 1;
    if (m->type->quals & Q_ATOMIC) {
        serr_decl(s, m, "bit-field%s%s%s has the atomic type '%s' (C17 6.7.2.1p5)",
                  m->name ? " '" : "", m->name ? m->name->name : "", m->name ? "'" : "",
                  type_str(s, m->type));
        return -1;
    }
    if (!is_bitfield_type(m->type)) {
        serr_decl(s, m, "bit-field%s%s%s has type '%s' (only _Bool, int, signed int and "
                  "unsigned int, C17 6.7.2.1p5)", m->name ? " '" : "",
                  m->name ? m->name->name : "", m->name ? "'" : "", type_str(s, m->type));
        return -1;
    }
    if (bit_width(s, m, type_bits, &width) < 0)
        return -1;
    if (has_attr(m->attrs, A_ALIGNED) || has_attr(m->attrs_after, A_ALIGNED) ||
        m->align != NULL) {
        sunsupported(s, m->file, m->line, "an alignment on a bit-field");
        return -1;
    }
    m->bwidth = width;
    m->bpacked = (unsigned char)(packed != 0);
    if (tag->kind == TY_UNION) {
        m->offset = 0;
        m->bit = 0;
        if ((width + 7u) / 8u > p->bytes)
            p->bytes = (width + 7u) / 8u;
        if (m->name != NULL && !packed && talign > *align)
            *align = talign;
        return 0;
    }
    if (width == 0) {
        /* to the next boundary of the type's alignment */
        if (p->bits != 0) {
            p->bytes++;
            p->bits = 0;
        }
        p->bytes = round_up(p->bytes, talign, &overflow);
    } else if (!packed) {
        uint64_t unit_start = p->bytes / talign * talign;
        uint64_t used = (p->bytes - unit_start) * 8 + p->bits;

        if (used + width > unit_bits) {
            p->bytes = unit_start + talign;
            p->bits = 0;
            if (p->bytes < unit_start)
                overflow = 1;
        }
    }
    if (overflow || p->bytes > SEMA_MAX_OBJECT - 16) {
        serr_decl(s, m, "struct is too large");
        return -1;
    }
    m->offset = p->bytes;
    m->bit = p->bits;
    p->bits += width;
    p->bytes += p->bits / 8;
    p->bits %= 8;
    if (m->name != NULL && !packed && talign > *align)
        *align = talign;
    return 0;
}

static int member_align(struct sema *s, struct decl *m, int packed, uint64_t *out)
{
    uint64_t natural = type_align(m->type), a = packed ? 1 : natural, attr;

    if (attr_align(s, m->attrs, &attr) < 0)
        return -1;
    if (attr > a)
        a = attr;
    if (attr_align(s, m->attrs_after, &attr) < 0)
        return -1;
    if (attr > a)
        a = attr;
    if (m->align != NULL) {
        uint64_t req;

        if (object_align(s, m, &req) < 0)
            return -1;
        if (req != 0 && req < natural) {
            serr_decl(s, m, "_Alignas cannot reduce the alignment of '%s' (C17 6.7.5p4)",
                      m->name ? m->name->name : "(anonymous)");
            return -1;
        }
        if (req > a)
            a = req;
    }
    *out = a;
    return 0;
}

static void layout_record(struct sema *s, struct tag *tag)
{
    struct pos p = { 0, 0 };
    uint64_t align = 1, attr = 0, size;
    int packed = has_attr(tag->attrs, A_PACKED), named = 0, ok = 1, overflow = 0;
    struct decl *m;
    unsigned nest = 0;

    tag->packed = (unsigned char)packed;
    if (attr_align(s, tag->attrs, &attr) < 0)
        ok = 0;
    for (m = tag->members; m != NULL && !sema_stopped(s); m = m->next) {
        uint64_t a, msize;
        int mpacked = packed || has_attr(m->attrs, A_PACKED) ||
                      has_attr(m->attrs_after, A_PACKED);

        if (m->kind == D_NONE) {
            if (m->assert_expr != NULL)
                m->assert_expr = static_assertion(s, m->assert_expr, m->assert_msg, m->file,
                                                  m->line);
            else {
                serr_decl(s, m, "declaration does not declare anything (C17 6.7.2.1p2)");
                ok = 0;
            }
            continue;
        }
        if (check_type(s, m->type, m->file, m->line) < 0 || check_attrs(s, m, AT_MEMBER) < 0) {
            ok = 0;
            continue;
        }
        if (m->width != NULL) {
            if (place_bitfield(s, tag, m, &p, &align, mpacked) < 0)
                ok = 0;
            else if (m->name != NULL)
                named = 1;
            continue;
        }
        if (m->type->kind == TY_FUNC) {
            serr_decl(s, m, "member '%s' declared as a function",
                      m->name ? m->name->name : "(anonymous)");
            ok = 0;
            continue;
        }
        if ((object_quals(m->type) & Q_ATOMIC) || (is_struct_union(elem_type(m->type)) &&
                                                   elem_type(m->type)->tag->has_atomic)) {
            if (mpacked) {
                /* it could be misaligned, and then no plain load or store is atomic */
                sunsupported(s, m->file, m->line, "an _Atomic object in a packed struct or "
                             "member");
                ok = 0;
                continue;
            }
            tag->has_atomic = 1;
        }
        if (!is_complete(m->type)) {
            int last = last_member(m);
            int flexible = m->type->kind == TY_ARRAY && !m->type->alen_known && last &&
                           is_complete(m->type->base);

            if (m->type->kind == TY_ARRAY && !m->type->alen_known && !last &&
                is_complete(m->type->base)) {
                serr_decl(s, m, "flexible array member '%s' is not the last member "
                          "(C17 6.7.2.1p18)", m->name ? m->name->name : "(anonymous)");
                ok = 0;
                continue;
            }
            /* ok: a refused member is not counted in named, but it may have a name */
            if (!flexible || tag->kind == TY_UNION || (!named && ok)) {
                if (flexible)
                    serr_decl(s, m, tag->kind == TY_UNION
                              ? "flexible array member in a union (C17 6.7.2.1p18)"
                              : "flexible array member in a struct with no named members "
                                "(C17 6.7.2.1p18)");
                else
                    serr_decl(s, m, "member '%s' has incomplete type '%s'",
                              m->name ? m->name->name : "(anonymous)", type_str(s, m->type));
                ok = 0;
                continue;
            }
            if (member_align(s, m, mpacked, &a) < 0) {
                ok = 0;
                continue;
            }
            if (p.bits != 0) {
                p.bytes++;
                p.bits = 0;
            }
            p.bytes = round_up(p.bytes, a, &overflow);
            m->offset = p.bytes;
            if (a > align)
                align = a;
            tag->has_flex = 1;
            continue;
        }
        if (is_struct_union(m->type) && m->type->tag->has_flex) {
            if (tag->kind == TY_UNION) {
                tag->has_flex = 1;
            } else {
                serr_decl(s, m, "a struct with a flexible array member cannot be a member "
                          "of a struct (C17 6.7.2.1p3)");
                ok = 0;
                continue;
            }
        }
        if (m->type->kind == TY_ARRAY) {
            const struct type *e = m->type;

            while (e->kind == TY_ARRAY)
                e = e->base;
            if (is_struct_union(e) && e->tag->has_flex) {
                serr_decl(s, m, "an array element cannot have a flexible array member "
                          "(C17 6.7.2.1p3)");
                ok = 0;
                continue;
            }
        }
        if (member_align(s, m, mpacked, &a) < 0 || type_size(m->type, &msize) < 0) {
            ok = 0;
            continue;
        }
        if ((object_quals(m->type) & Q_CONST) || (is_struct_union(elem_type(m->type)) &&
                                                  elem_type(m->type)->tag->has_const))
            tag->has_const = 1;
        if (agg_depth(m->type) > nest)
            nest = agg_depth(m->type);
        if (m->name != NULL || is_struct_union(m->type))
            named = 1;
        if (a > align)
            align = a;
        if (tag->kind == TY_UNION) {
            m->offset = 0;
            if (msize > p.bytes)
                p.bytes = msize;
            continue;
        }
        if (p.bits != 0) {
            p.bytes++;
            p.bits = 0;
        }
        p.bytes = round_up(p.bytes, a, &overflow);
        m->offset = p.bytes;
        if (overflow || msize > SEMA_MAX_OBJECT - p.bytes) {
            serr_decl(s, m, "%s is too large", tag->kind == TY_STRUCT ? "struct" : "union");
            ok = 0;
            break;
        }
        p.bytes += msize;
    }
    if (!ok || sema_stopped(s))
        goto done;
    if (!named) {
        serr_at(s, tag->def_file, tag->def_line, "%s has no named members (C17 6.7.2.1p8)",
                tag->kind == TY_STRUCT ? "struct" : "union");
        goto done;
    }
    if (nest + 1 > CC_MAX_TREE_DEPTH) {
        serr_at(s, tag->def_file, tag->def_line, "struct or union nested too deeply (limit "
                "%u levels)", CC_MAX_TREE_DEPTH);
        goto done;
    }
    if (attr > align)
        align = attr;
    size = p.bytes + (p.bits != 0);
    size = round_up(size, align, &overflow);
    if (overflow) {
        serr_at(s, tag->def_file, tag->def_line, "%s is too large",
                tag->kind == TY_STRUCT ? "struct" : "union");
        goto done;
    }
    if (build_index(s, tag) < 0)
        goto done;
    tag->size = size;
    tag->align = align;
    tag->nest = nest + 1;
    tag->complete = 1;
done:
    ;
}

/* ------------------------------------------------------------------ enum */

/*
 * Evaluates the enumerators of `tag` in order up to `upto` (all when NULL): each
 * value is an integer constant expression representable as int, or the previous
 * value plus one (C17 6.7.2.2p2-3). Evaluation is incremental because an enumerator
 * can be used before its enum's definition completes (in a struct defined inside a
 * later enumerator's value). evaluated: 1 done, 2 failed.
 */
/*
 * Evaluates the enumerators of `tag` in order, up to `upto` (NULL: all). It resumes
 * where the previous call stopped (tag->eresume), so evaluating every enumerator
 * through enum_value() is linear however often earlier ones are asked for.
 */
static void eval_enumerators(struct sema *s, struct tag *tag, const struct decl *upto)
{
    struct decl *d = tag->estarted ? tag->eresume : tag->enumerators;
    int64_t next = tag->estarted ? tag->enext : 0;
    int have_next = tag->estarted ? tag->ehave : 1;

    for (; d != NULL && !sema_stopped(s); d = d->next) {
        int64_t value = next;

        if (d->evaluated) {
            have_next = d->evaluated == 1;
            next = d->evalue + 1;
            if (d == upto)
                return;
            continue;
        }
        d->evaluated = 2;
        if (d->attrs != NULL || d->attrs_after != NULL)
            serr_decl(s, d, "attribute not allowed on an enumerator");
        if (d->value != NULL) {
            struct node *e = rexpr(s, d->value);
            struct cint v;

            d->value = e;
            have_next = 0;
            if (is_error(e->ety)) {
                ;
            } else if (!is_integer(e->ety) || e->cst != CK_INT) {
                serr(s, e, "enumerator value for '%s' is not an integer constant expression",
                     d->name->name);
            } else if (const_int(s, e, "enumerator value", &v) < 0) {
                ;
            } else if (!ci_fits_value(v, is_signed_kind(int_kind(e->ety)), 32, 1)) {
                serr(s, e, "enumerator value for '%s' is not representable as int "
                     "(C17 6.7.2.2p2)", d->name->name);
            } else {
                value = ci_to_i64(v);
                have_next = 1;
            }
        } else if (have_next && next > 2147483647) {
            serr_decl(s, d, "overflow in enumeration value '%s' (not representable as int)",
                      d->name->name);
            have_next = 0;
        }
        if (have_next) {
            d->evalue = value;
            d->evaluated = 1;
            next = value + 1;
        }
        tag->eresume = d->next;
        tag->enext = next;
        tag->ehave = (unsigned char)have_next;
        tag->estarted = 1;
        if (d == upto)
            return;
    }
}

/* The value of an enumerator; 0, or -1 if it has none (after an error). */
int enum_value(struct sema *s, struct decl *d, int64_t *v)
{
    if (!d->evaluated && d->deftag != NULL)
        eval_enumerators(s, d->deftag, d);
    *v = d->evalue;
    return d->evaluated == 1 ? 0 : -1;
}

static void layout_enum(struct sema *s, struct tag *tag)
{
    struct decl *d;
    int negative = 0;

    eval_enumerators(s, tag, NULL);
    for (d = tag->enumerators; d != NULL; d = d->next) {
        if (d->evaluated == 1 && d->evalue < 0)
            negative = 1;
    }
    if (has_attr(tag->attrs, A_PACKED))
        sunsupported(s, tag->def_file, tag->def_line, "__attribute__((packed)) on an enum");
    if (has_attr(tag->attrs, A_ALIGNED))
        sunsupported(s, tag->def_file, tag->def_line, "__attribute__((aligned)) on an enum");
    /* GCC's choice for C17 (implementation-defined, 6.7.2.2p4): unsigned int unless a
     * value is negative. */
    tag->under = (unsigned char)(negative ? TY_INT : TY_UINT);
    tag->size = 4;
    tag->align = 4;
    tag->nest = 1;
    tag->complete = 1;
}

/* Lays out a struct, union or enum whose definition just completed. */
void layout_tag(struct sema *s, struct tag *tag, const char *file, unsigned line)
{
    (void)file;
    (void)line;
    if (tag->complete || tag->busy)
        return;
    tag->busy = 1;
    tag_attrs(s, tag);
    if (tag->kind == TY_ENUM)
        layout_enum(s, tag);
    else
        layout_record(s, tag);
    tag->busy = 0;
}
