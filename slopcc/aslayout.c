/*
 * slopas: layout after the last line.
 *
 * Branch relaxation. A jmp or jcc whose target is a label in its own section (and
 * not weak) starts in the short form (2 bytes, 8-bit displacement); every other jump
 * is near (5 or 6 bytes) with a relocation. The first estimate gives every item its
 * address with local jumps short and alignment padding computed from the address
 * reached. Then passes run in address order until one changes nothing; a pass keeps a
 * running "stretch" (how much the items before have grown in this pass) and for each
 * item in turn:
 *   - its address is its address of the last pass plus the stretch;
 *   - an alignment gets the padding for that address;
 *   - a short jump computes its displacement to the target: a target before the jump
 *     has its address of this pass; a target after it has its address of the last
 *     pass, plus the stretch if the stretch is negative or no alignment lies between
 *     jump and target; if the stretch is positive, an alignment lies between and that
 *     address is below the jump's displacement field, the jump is left alone in
 *     this pass. A displacement outside -128..127 makes the jump near for good.
 * Jumps never shrink. This is the behaviour GNU as shows (README §11 describes how it
 * was established); it is not always the smallest layout -- a jump grown in an early
 * pass stays near when alignment padding later shrinks -- and slopas follows it so
 * that the bytes are the same. slopas-diff and slopas-fuzz compare them.
 *
 * Then every fixup is resolved: into bytes when its value is known (a constant, a
 * difference of labels in one section, a PC-relative reference to a local label in
 * its own section), else into a relocation, against the section symbol plus offset
 * for a local label -- except in a mergeable section when the reference is PC-relative or
 * has an addend, where the label itself is kept -- and against the symbol for anything
 * global, weak, common or undefined. A thread-local symbol (a label in a SHF_TLS section, or an
 * undefined symbol used with a TLS operator) is always named by its relocation, and is
 * only reached through a TLS operator or by a jump in its own section.
 */

#include <string.h>

#include "as.h"
#include "aself.h"

/* The NOP sequences of GNU as for x86-64: the recommended multi-byte NOPs of the
 * Intel manual (NOP, Vol. 2B) for 1-9 bytes, then with one and two 66/2e prefixes. */
static const unsigned char nops[12][11] = {
    { 0 },
    { 0x90 },
    { 0x66, 0x90 },
    { 0x0f, 0x1f, 0x00 },
    { 0x0f, 0x1f, 0x40, 0x00 },
    { 0x0f, 0x1f, 0x44, 0x00, 0x00 },
    { 0x66, 0x0f, 0x1f, 0x44, 0x00, 0x00 },
    { 0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00 },
    { 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x66, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 },
};

/* Padding of n bytes: after data a single 0x90 first. Then, for more than seven
 * 11-byte NOPs (88 bytes or more), a jump over the rest: jmp rel8 if the rest is at
 * most 127 bytes, else jmp rel32. Then the remainder of the rest modulo 11 as one
 * NOP, then 11-byte NOPs. All as GNU as writes them. */
static void nop_fill(unsigned char *out, uint64_t n, int after_data)
{
    uint64_t rest;

    if (n == 0)
        return;
    if (after_data) {
        *out++ = 0x90;
        n--;
    }
    if (n >= 88) {
        if (n - 2 <= 127) {
            *out++ = 0xeb;
            *out++ = (unsigned char)(n - 2);
            n -= 2;
        } else {
            *out++ = 0xe9;
            elf_wr32(out, (uint32_t)(n - 5));
            out += 4;
            n -= 5;
        }
    }
    rest = n % 11u;
    if (rest) {
        memcpy(out, nops[rest], (size_t)rest);
        out += rest;
    }
    for (n -= rest; n > 0; n -= 11u) {
        memcpy(out, nops[11], 11);
        out += 11;
    }
}

static uint64_t align_size(const struct as_item *it, uint64_t addr)
{
    uint64_t a = (uint64_t)1 << it->p2, pad = (a - (addr & (a - 1u))) & (a - 1u);

    if (it->max != 0 && pad > it->max)
        return 0;
    return pad;
}

uint64_t as_pos_addr(struct as *as, const struct as_pos *pos)
{
    struct as_sec *sec = as_sec(as, pos->sec);

    return pos->fixed + sec->prefix[pos->nvar];
}

static int is_local(const struct as_sym *s)
{
    return s->bind == BIND_NONE || s->bind == BIND_LOCAL;
}

/* The label a jump targets if it is resolved in its own section, else NULL. As GNU as
 * does: a jump through a local .set alias is local whatever the label's binding; a jump
 * to a weak symbol, or through a weak alias, is relocated; a jump to a global label (or
 * through a global alias) in its own section is resolved there. */
static struct as_sym *local_target(struct as *as, uint32_t secidx, struct as_item *it,
                                   int64_t *addend)
{
    struct as_sym *w = it->target.add;
    struct as_value r;

    if (as_resolve_sym(as, it->target.add, &r, it->line) < 0)
        return NULL;
    *addend = (int64_t)((uint64_t)r.c + (uint64_t)it->target.c);
    if (r.add == NULL) {
        as_error_at(as, it->line, "jump to an absolute address is not supported");
        return NULL;
    }
    if (r.add->kind != SK_LABEL || r.add->pos.sec != secidx)
        return NULL;
    if (w->kind == SK_EQU && is_local(w))
        return r.add;
    if (w->bind == BIND_WEAK || r.add->bind == BIND_WEAK)
        return NULL;
    return r.add;
}

/* Fenwick tree over the item sizes: fw_sum(t, i) is the total size of items 0..i-1. */
static void fw_add(uint64_t *t, size_t n, size_t i, uint64_t d)
{
    for (i++; i <= n; i += i & (~i + 1u))
        t[i] += d;
}

static uint64_t fw_sum(const uint64_t *t, size_t i)
{
    uint64_t sum = 0;

    for (; i > 0; i -= i & (~i + 1u))
        sum += t[i];
    return sum;
}

/* A min-heap of item indices; `stamp` keeps an index from entering twice per pass. */
struct heap {
    uint32_t *v;
    uint32_t *stamp;
    size_t n;
};

static void heap_push(struct heap *h, uint32_t i, uint32_t pass)
{
    size_t k;

    if (h->stamp[i] == pass)
        return;
    h->stamp[i] = pass;
    for (k = h->n++; k > 0 && h->v[(k - 1u) / 2u] > i; k = (k - 1u) / 2u)
        h->v[k] = h->v[(k - 1u) / 2u];
    h->v[k] = i;
}

static uint32_t heap_pop(struct heap *h)
{
    uint32_t top = h->v[0], last = h->v[--h->n];
    size_t k = 0;

    for (;;) {
        size_t c = 2u * k + 1u;

        if (c >= h->n)
            break;
        if (c + 1u < h->n && h->v[c + 1u] < h->v[c])
            c++;
        if (h->v[c] >= last)
            break;
        h->v[k] = h->v[c];
        k = c;
    }
    if (h->n > 0)
        h->v[k] = last;
    return top;
}

/* A local jump whose span holds more jumps than this is "wide" (README §11). */
#define WIDE 64u

struct relax {
    struct as *as;
    struct as_sec *sec;
    size_t n;
    uint64_t *fw;        /* Fenwick tree of the current sizes */
    uint64_t *tfix;      /* local jump: fixed offset of the target plus the addend */
    uint32_t *tvar;      /* local jump: items before the target */
    uint32_t *nalign;    /* alignments among items 0..i */
    uint32_t *nextalign; /* the first alignment after item i (n: none) */
    uint32_t *jrank;     /* local jumps among items 0..i-1 */
    uint32_t *jumps;     /* the local jumps, in order */
    uint32_t *wide;      /* the wide local jumps */
    size_t njumps, nwide;
    struct heap cur, next;
    uint32_t pass;
    uint64_t *work;
};

static int spans(const struct relax *r, uint32_t i, uint32_t c)
{
    uint32_t k = r->tvar[i];

    return k > i ? c > i && c < k : c >= k && c < i;
}

/* Item c changed size in this pass: the short jumps across it are evaluated again, a
 * backward one later in this pass, a forward one in the next (it has been evaluated
 * in this pass already). */
static void changed(struct relax *r, uint32_t c)
{
    size_t lo = r->jrank[c] > WIDE + 1u ? r->jrank[c] - WIDE - 1u : 0, j;
    size_t hi = r->jrank[c] + WIDE + 1u < r->njumps ? r->jrank[c] + WIDE + 1u : r->njumps;

    for (j = lo; j < hi; j++) {
        uint32_t i = r->jumps[j];

        if (!((struct as_item *)as_vec_at(&r->sec->items, i))->big && spans(r, i, c))
            heap_push(i > c ? &r->cur : &r->next, i, i > c ? r->pass : r->pass + 1u);
    }
    for (j = 0; j < r->nwide; j++) {
        uint32_t i = r->wide[j];

        if (!((struct as_item *)as_vec_at(&r->sec->items, i))->big && spans(r, i, c))
            heap_push(i > c ? &r->cur : &r->next, i, i > c ? r->pass : r->pass + 1u);
    }
    *r->work += hi - lo + r->nwide;
}

/* One section: see the comment at the top. The passes are those described there, but a
 * pass evaluates only the items whose result can differ from their last one (README
 * §11): every item in the first pass; then an alignment reached with a non-zero
 * stretch, a short jump across an item that changed (a backward one in the same pass,
 * a forward one in the next), and a forward jump left alone or held back by an
 * alignment in the last pass. prefix[k] is the total size of items 0..k-1, so the
 * address of a label after k items at fixed offset f is f + prefix[k]. */
static int relax_section(struct as *as, uint32_t s, struct as_sec *sec, uint64_t *work,
                         uint64_t *total)
{
    size_t n = sec->items.count, i;
    uint64_t sum = 0;
    struct relax r;
    int grew;

    memset(&r, 0, sizeof r);
    r.as = as;
    r.sec = sec;
    r.n = n;
    r.work = work;
    sec->prefix = as_alloc(as, (n + 1u) * sizeof *sec->prefix);
    r.fw = as_zalloc(as, (n + 1u) * sizeof *r.fw);
    r.tfix = as_alloc(as, (n + 1u) * sizeof *r.tfix);
    r.tvar = as_alloc(as, (n + 1u) * sizeof *r.tvar);
    r.nalign = as_alloc(as, (n + 1u) * sizeof *r.nalign);
    r.nextalign = as_alloc(as, (n + 1u) * sizeof *r.nextalign);
    r.jrank = as_alloc(as, (n + 1u) * sizeof *r.jrank);
    r.jumps = as_alloc(as, (n + 1u) * sizeof *r.jumps);
    r.wide = as_alloc(as, (n + 1u) * sizeof *r.wide);
    r.cur.v = as_alloc(as, (n + 1u) * sizeof *r.cur.v);
    r.cur.stamp = as_zalloc(as, (n + 1u) * sizeof *r.cur.stamp);
    r.next.v = as_alloc(as, (n + 1u) * sizeof *r.next.v);
    r.next.stamp = as_zalloc(as, (n + 1u) * sizeof *r.next.stamp);
    if (sec->prefix == NULL || r.fw == NULL || r.tfix == NULL || r.tvar == NULL ||
        r.nalign == NULL || r.nextalign == NULL || r.jrank == NULL || r.jumps == NULL ||
        r.wide == NULL || r.cur.v == NULL || r.cur.stamp == NULL || r.next.v == NULL ||
        r.next.stamp == NULL)
        return -1;
    if (n >= UINT32_MAX - 2u) {
        as_error_at(as, as->line, "too many jumps and alignments in section %s", sec->name);
        return -1;
    }
    /* first estimate: local jumps short, alignment from the address so far */
    for (i = 0; i < n; i++) {
        struct as_item *it = as_vec_at(&sec->items, i);

        r.nalign[i] = i ? r.nalign[i - 1] : 0u;
        r.jrank[i] = (uint32_t)r.njumps;
        sec->prefix[i] = sum;
        it->addr = it->fixed + sum;
        if (it->kind == IT_ALIGN) {
            it->size = align_size(it, it->addr);
            r.nalign[i]++;
        } else {
            int64_t addend;
            struct as_sym *t = local_target(as, s, it, &addend);

            if (as->errors)
                return -1;
            it->local = t != NULL;
            it->big = !it->local;
            it->size = it->big ? (it->kind == IT_JMP ? 5u : 6u) : 2u;
            if (t != NULL) {
                r.tvar[i] = t->pos.nvar;
                r.tfix[i] = t->pos.fixed + (uint64_t)addend;
                r.jumps[r.njumps++] = (uint32_t)i;
            }
        }
        fw_add(r.fw, n, i, it->size);
        sum += it->size;
    }
    r.jrank[n] = (uint32_t)r.njumps;
    sec->prefix[n] = sum;
    r.nextalign[n] = (uint32_t)n;
    for (i = n; i-- > 0;) {
        struct as_item *next = i + 1u < n ? as_vec_at(&sec->items, i + 1u) : NULL;

        r.nextalign[i] = next != NULL && next->kind == IT_ALIGN ? (uint32_t)(i + 1u)
                                                                 : r.nextalign[i + 1u];
    }
    for (i = 0; i < r.njumps; i++) {
        uint32_t j = r.jumps[i], k = r.tvar[j];
        uint32_t inside = k > j ? r.jrank[k] - r.jrank[j + 1u] : r.jrank[j] - r.jrank[k];

        if (inside > WIDE)
            r.wide[r.nwide++] = j;
    }
    /* the first pass evaluates every item */
    r.pass = 1;
    for (i = 0; i < n; i++)
        heap_push(&r.cur, (uint32_t)i, 1u);
    /* passes until nothing changes */
    do {
        int64_t stretch = 0;
        struct heap h;

        grew = 0;
        while (r.cur.n > 0) {
            uint32_t c = heap_pop(&r.cur);
            struct as_item *it = as_vec_at(&sec->items, c);
            uint64_t size = it->size, addr = it->fixed + fw_sum(r.fw, c), target;
            int64_t disp;
            uint32_t k;

            if (it->kind == IT_ALIGN) {
                size = align_size(it, addr);
            } else if (!it->big) {
                k = r.tvar[c];
                if (k <= c) {
                    target = r.tfix[c] + fw_sum(r.fw, k);
                } else {
                    /* a forward target: its address from the last pass (the items from
                     * c on have not changed yet in this pass), moved by the growth so
                     * far if no alignment lies between */
                    target = r.tfix[c] + fw_sum(r.fw, k) - (uint64_t)stretch;
                    if (stretch < 0 || (stretch > 0 && r.nalign[k - 1u] == r.nalign[c])) {
                        target += (uint64_t)stretch;
                    } else if (stretch > 0) {
                        if (target < addr + 1u)
                            target = addr + 2u; /* left as it is in this pass */
                        heap_push(&r.next, c, r.pass + 1u);
                    }
                }
                disp = (int64_t)(target - (addr + 2u));
                if (disp < -128 || disp > 127) {
                    it->big = 1;
                    size = it->kind == IT_JMP ? 5u : 6u;
                }
            }
            if (size != it->size) {
                grew = 1;
                stretch += (int64_t)(size - it->size);
                fw_add(r.fw, n, c, size - it->size);
                it->size = size;
                changed(&r, c);
            }
            if (stretch != 0 && r.nextalign[c] < n)
                heap_push(&r.cur, r.nextalign[c], r.pass);
            if (++*work > AS_MAX_RELAX_WORK) {
                as_error_at(as, it->line, "branch relaxation of section %s needs too much work "
                            "(limit of %u item evaluations)", sec->name, AS_MAX_RELAX_WORK);
                return -1;
            }
        }
        h = r.cur;
        r.cur = r.next;
        r.next = h;
        r.pass++;
    } while (grew);
    /* the final addresses; the limit on the bytes of all sections (grow() checked the
     * fixed bytes) is checked again with the padding and jumps, at the first item that
     * ends beyond it */
    sum = 0;
    for (i = 0; i < n; i++) {
        struct as_item *it = as_vec_at(&sec->items, i);

        sec->prefix[i] = sum;
        it->addr = it->fixed + sum;
        sum += it->size;
        if (it->addr + it->size > AS_MAX_SECTION_SIZE - *total ||
            (i + 1u == n && sec->fixed + sum > AS_MAX_SECTION_SIZE - *total)) {
            as_error_at(as, it->line, "section %s too large (more than %u bytes in all "
                        "sections)", sec->name, AS_MAX_SECTION_SIZE);
            return -1;
        }
    }
    sec->prefix[n] = sum;
    sec->size = sec->fixed + sec->prefix[n];
    *total += sec->size;
    return 0;
}

static int relax(struct as *as)
{
    size_t s;
    uint64_t work = 0, total = 0;

    for (s = 0; s < as->secs.count; s++) {
        if (relax_section(as, (uint32_t)s, as_sec(as, (uint32_t)s), &work, &total) < 0)
            return -1;
    }
    return 0;
}

static void put_le(unsigned char *p, uint64_t v, int size)
{
    int i;

    for (i = 0; i < size; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static int field_fits(int64_t v, int size, int kind, int signed_only)
{
    if (size == 8)
        return 1;
    if (kind != FK_DATA || signed_only)
        return v >= -((int64_t)1 << (size * 8 - 1)) && v < ((int64_t)1 << (size * 8 - 1));
    return v >= -((int64_t)1 << (size * 8 - 1)) && v < ((int64_t)1 << (size * 8));
}

static int add_reloc(struct as *as, struct as_sec *sec, uint64_t offset, uint32_t type,
                     struct as_sym *sym, int64_t addend)
{
    struct as_reloc *r = as_vec_push(as, &sec->relocs);

    if (r == NULL)
        return -1;
    r->offset = offset;
    r->type = type;
    r->sym = sym;
    r->addend = addend;
    return 0;
}

/* `plt`: a call or jump names a symbol without an addend, the only case in which GNU as
 * gives R_X86_64_PLT32 (with an addend it gives R_X86_64_PC32). */
static uint32_t reloc_type(int kind, int size, int plt)
{
    switch (kind) {
    case FK_S32: return R_X86_64_32S;
    case FK_PC32: return R_X86_64_PC32;
    case FK_TPOFF: return R_X86_64_TPOFF32;
    case FK_GOTTPOFF: return R_X86_64_GOTTPOFF;
    case FK_DTPOFF: return R_X86_64_DTPOFF64;
    case FK_BRANCH: return plt ? R_X86_64_PLT32 : R_X86_64_PC32;
    default:
        return size == 8 ? R_X86_64_64 : size == 4 ? R_X86_64_32 : size == 2 ? R_X86_64_16
                                                                           : R_X86_64_8;
    }
}

/* Checks that a symbol and the operator it is used with agree: the TLS operators need
 * a thread-local symbol, which nothing else may refer to (D-142 choice 30). `w` is the
 * symbol the input names, `t` the one it stands for (NULL: a constant). */
static int check_tls(struct as *as, const struct as_fix *f, const struct as_sym *w,
                     struct as_sym *t)
{
    int op = f->val.op, in_tls;

    if (t == NULL) {
        if (op == OP_NONE)
            return 0;
        as_error_at(as, f->line, "%s%s: the symbol is a constant", w->name, as_op_name(op));
        return -1;
    }
    in_tls = t->kind == SK_LABEL && (as_sec(as, t->pos.sec)->flags & SHF_TLS) != 0;
    if (op == OP_NONE) {
        if (!in_tls)
            return 0;
        as_error_at(as, f->line, "thread-local symbol %s used without a TLS operator "
                    "such as @tpoff (not supported)",
                    w->len ? w->name : "(numeric label or .)");
        return -1;
    }
    if (t->type == STT_FUNC || w->type == STT_FUNC || (t->kind != SK_UNDEF && !in_tls)) {
        as_error_at(as, f->line, "%s%s: the symbol is not thread-local", w->name,
                    as_op_name(op));
        return -1;
    }
    t->tls = 1;
    return 0;
}

/* Is the symbol, or one it is set to, global or weak? */
static int reaches_global(const struct as_sym *s)
{
    while (s->kind == SK_EQU && is_local(s))
        s = s->equ.add;
    return !is_local(s);
}

/* Resolves one fixup of section `sec` (its bytes in `out`). */
static int resolve(struct as *as, struct as_sec *sec, unsigned char *out, const struct as_fix *f)
{
    uint64_t p = as_pos_addr(as, &f->pos);
    int pcrel = f->kind == FK_PC32 || f->kind == FK_BRANCH || f->kind == FK_GOTTPOFF;
    struct as_value a, b;
    struct as_sym *w, *named = NULL;
    int local = 0, plt = f->kind == FK_BRANCH && f->val.c == 0 && (f->jump || f->fwd);
    int64_t v, addend;

    if (f->val.add != NULL && as_resolve_sym(as, f->val.add, &a, f->line) < 0)
        return -1;
    if (f->val.add == NULL)
        memset(&a, 0, sizeof a);
    if (f->val.sub != NULL) {
        if (as_resolve_sym(as, f->val.sub, &b, f->line) < 0)
            return -1;
        if (pcrel || a.add == NULL || b.add == NULL || a.add->kind != SK_LABEL ||
            b.add->kind != SK_LABEL || a.add->pos.sec != b.add->pos.sec) {
            as_error_at(as, f->line, "difference of symbols that are not labels in one "
                        "section (not supported)");
            return -1;
        }
        v = (int64_t)(as_pos_addr(as, &a.add->pos) + (uint64_t)a.c -
                      as_pos_addr(as, &b.add->pos) - (uint64_t)b.c + (uint64_t)f->val.c);
        a.add = NULL;
    } else {
        v = (int64_t)((uint64_t)a.c + (uint64_t)f->val.c);
        if (f->val.add != NULL && check_tls(as, f, f->val.add, a.add) < 0)
            return -1;
    }
    if (a.add == NULL) {
        if (pcrel) {
            as_error_at(as, f->line, "PC-relative reference to an absolute value (not "
                        "supported)");
            return -1;
        }
        if (f->val.add != NULL && f->val.sub == NULL && reaches_global(f->val.add)) {
            /* GNU as writes a relocation */
            as_error_at(as, f->line, "global constant %s used before its value is known (not "
                        "supported)", f->val.add->name);
            return -1;
        }
        if (!field_fits(v, f->size, f->kind, 0)) {
            as_error_at(as, f->line, "value %lld does not fit in %d byte%s", (long long)v,
                        f->size, f->size > 1 ? "s" : "");
            return -1;
        }
        put_le(out + p, (uint64_t)v, f->size);
        return 0;
    }
    if (a.add->kind == SK_UNDEF && a.add->temp) {
        as_error_at(as, f->line, "local symbol %s is not defined",
                    a.add->len ? a.add->name : "(numeric label)");
        return -1;
    }
    if (a.add->kind == SK_UNDEF && a.add->bind == BIND_LOCAL) {
        as_error_at(as, f->line, "symbol %s is declared .local but not defined", a.add->name);
        return -1;
    }
    /* A symbol set by .set: a local one stands for the symbol it reaches, and a label
     * reached so is treated as a local one; a global or weak one is named by the
     * relocation itself (as GNU as does). */
    w = f->val.add;
    if (w->kind == SK_EQU && is_local(w))
        local = a.add->kind == SK_LABEL;
    else if (w->kind == SK_EQU)
        named = w;
    else
        local = a.add->kind == SK_LABEL && is_local(a.add);
    if (pcrel) {
        v = (int64_t)((uint64_t)v - (uint64_t)f->pcadj);
        if (local && a.add->pos.sec == f->pos.sec) {
            int64_t d = (int64_t)(as_pos_addr(as, &a.add->pos) + (uint64_t)v - p);

            if (f->kind == FK_GOTTPOFF) {
                /* GNU as writes the distance to the variable, not to its GOT slot */
                as_error_at(as, f->line, "%s@gottpoff in the section of the symbol itself "
                            "(not supported)", f->val.add->name);
                return -1;
            }
            if (!field_fits(d, f->size, f->kind, 1)) {
                as_error_at(as, f->line, "PC-relative displacement out of range");
                return -1;
            }
            put_le(out + p, (uint64_t)d, f->size);
            return 0;
        }
    }
    /* Without the offset of a .set: the relocation may name the symbol that has it. */
    addend = (int64_t)((uint64_t)v - (uint64_t)a.c);
    if (local) {
        struct as_sec *ts = as_sec(as, a.add->pos.sec);

        if ((ts->flags & SHF_TLS) ||
            ((ts->flags & SHF_MERGE) && (pcrel || addend != 0))) {
            /* the symbol the input names (it may be set to the label by .set) */
            if (as_sym_place(as, w) < 0)
                return -1;
            named = w;
            plt = plt && !f->jump;
        } else {
            named = ts->sym;
            addend = (int64_t)(as_pos_addr(as, &a.add->pos) + (uint64_t)v);
            plt = 0;
        }
        named->kept = 1;
    } else if (named == NULL) {
        named = a.add;
        addend = v;
    }
    if (as_is_got(named) && f->size >= 4 && f->val.op == OP_NONE &&
        (f->kind != FK_BRANCH || f->val.c != 0)) {
        /* GNU as writes R_X86_64_GOTPC32 or GOTPC64 */
        as_error_at(as, f->line, "_GLOBAL_OFFSET_TABLE_ is only supported as the target of a "
                    "call or jump, or with a TLS operator");
        return -1;
    }
    return add_reloc(as, sec, p, reloc_type(f->kind, f->size, plt), named, addend);
}

/* Final contents of one section: fixed bytes with the items in between. */
static int build(struct as *as, uint32_t s, struct as_sec *sec, unsigned char **outp)
{
    unsigned char *out;
    size_t n = sec->items.count, i;
    uint64_t from = 0;

    *outp = NULL;
    if (sec->type == SHT_NOBITS)
        return 0;
    out = as_zalloc(as, (size_t)sec->size + 1u);
    if (out == NULL)
        return -1;
    for (i = 0; i < n; i++) {
        struct as_item *it = as_vec_at(&sec->items, i);
        unsigned char *q = out + it->addr;

        as_bytes_read(&sec->data, from, it->fixed - from, out + from + sec->prefix[i]);
        from = it->fixed;
        if (it->kind == IT_ALIGN) {
            if (it->fill_nop)
                nop_fill(q, it->size, it->after_data);
            else
                memset(q, it->fill, (size_t)it->size);
        } else if (!it->big) {
            int64_t addend = 0, d;
            struct as_sym *t = local_target(as, s, it, &addend);

            if (t == NULL) /* relaxation found it local; only an error gets here */
                return -1;
            d = (int64_t)(as_pos_addr(as, &t->pos) + (uint64_t)addend - (it->addr + 2u));
            q[0] = it->kind == IT_JMP ? 0xeb : (unsigned char)(0x70u + it->cc);
            q[1] = (unsigned char)d;
        } else {
            int len = it->kind == IT_JMP ? 1 : 2;

            if (it->kind == IT_JMP) {
                q[0] = 0xe9;
            } else {
                q[0] = 0x0f;
                q[1] = (unsigned char)(0x80u + it->cc);
            }
            if (it->local) {
                int64_t addend = 0, d;
                struct as_sym *t = local_target(as, s, it, &addend);

                if (t == NULL)
                    return -1;
                d = (int64_t)(as_pos_addr(as, &t->pos) + (uint64_t)addend -
                              (it->addr + it->size));
                if (d < INT32_MIN || d > INT32_MAX)
                    as_error_at(as, it->line, "jump displacement out of range");
                put_le(q + len, (uint64_t)d, 4);
            }
        }
    }
    as_bytes_read(&sec->data, from, sec->fixed - from, out + from + sec->prefix[n]);
    *outp = out;
    return 0;
}

static int jump_relocs(struct as *as, struct as_sec *sec, uint32_t s, unsigned char *out)
{
    size_t i;

    for (i = 0; i < sec->items.count; i++) {
        struct as_item *it = as_vec_at(&sec->items, i);
        struct as_fix f;

        if (it->kind == IT_ALIGN || it->local)
            continue;
        memset(&f, 0, sizeof f);
        /* the field lies inside the item: its fixed offset is taken relative to the
         * sizes of the items before it */
        f.pos.sec = s;
        f.pos.nvar = (uint32_t)i;
        f.pos.fixed = it->addr + (it->kind == IT_JMP ? 1u : 2u) - sec->prefix[i];
        f.size = 4;
        f.kind = FK_BRANCH;
        f.jump = 1;
        f.pcadj = 4;
        f.val = it->target;
        f.line = it->line;
        if (resolve(as, sec, out, &f) < 0)
            return -1;
    }
    return 0;
}

int as_layout(struct as *as)
{
    size_t s;

    if (relax(as) < 0)
        return -1;
    as->out = as_zalloc(as, (as->secs.count + 1u) * sizeof *as->out);
    if (as->out == NULL)
        return -1;
    for (s = 0; s < as->secs.count; s++) {
        struct as_sec *sec = as_sec(as, (uint32_t)s);
        size_t i;

        if (build(as, (uint32_t)s, sec, &as->out[s]) < 0)
            return -1;
        for (i = 0; i < sec->fixes.count; i++) {
            if (resolve(as, sec, as->out[s], as_vec_at(&sec->fixes, i)) < 0 &&
                as->stop)
                return -1;
        }
        if (jump_relocs(as, sec, (uint32_t)s, as->out[s]) < 0 && as->stop)
            return -1;
    }
    return as->errors ? -1 : 0;
}
