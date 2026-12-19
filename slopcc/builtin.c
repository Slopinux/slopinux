/*
 * GCC's __builtin_* and __atomic_* names that Slopinux's sources use (owner decision of
 * 2026-12-06, D-200; docs/slopcc/README.md §5 lists each use and the sub-item that
 * generates its code).
 *
 * Each builtin is parsed as a call-like expression (N_BUILTIN) with a fixed number
 * of operands; va_arg takes a type name and offsetof a type name and a member
 * designator. `signature` documents the result and parameter types that semantic
 * analysis (14c) gives them: "real-floating" and "integer" mark type-generic
 * operands; in the __atomic_* signatures T is the type the first argument points to and
 * `order` a memory order (__ATOMIC_*, GCC's "Built-in Functions for Memory Model Aware
 * Atomic Operations"). A __builtin_ or __atomic_ name that is not in the table is an
 * ordinary undeclared identifier (an error).
 *
 * __builtin_va_list is the x86-64 SysV va_list (ABI 3.5.7): a predefined typedef
 * for `struct __va_list_tag [1]`, so that it decays to a pointer as a parameter
 * exactly as GCC's does.
 */

#include <string.h>

#include "cc.h"

static const struct builtin_info table[] = {
    { "__builtin_va_start", B_VA_START, BF_CALL, 2, "void (va_list, last named parameter)" },
    { "__builtin_va_arg", B_VA_ARG, BF_VA_ARG, 2, "type (va_list, type-name)" },
    { "__builtin_va_end", B_VA_END, BF_CALL, 1, "void (va_list)" },
    { "__builtin_va_copy", B_VA_COPY, BF_CALL, 2, "void (va_list, va_list)" },
    { "__builtin_offsetof", B_OFFSETOF, BF_OFFSETOF, 2,
      "unsigned long (type-name, member-designator)" },
    { "__builtin_huge_val", B_HUGE_VAL, BF_CALL, 0, "double (void)" },
    { "__builtin_huge_valf", B_HUGE_VALF, BF_CALL, 0, "float (void)" },
    { "__builtin_huge_vall", B_HUGE_VALL, BF_CALL, 0, "long double (void)" },
    { "__builtin_inf", B_INF, BF_CALL, 0, "double (void)" },
    { "__builtin_inff", B_INFF, BF_CALL, 0, "float (void)" },
    { "__builtin_infl", B_INFL, BF_CALL, 0, "long double (void)" },
    { "__builtin_nan", B_NAN, BF_CALL, 1, "double (const char *)" },
    { "__builtin_nanf", B_NANF, BF_CALL, 1, "float (const char *)" },
    { "__builtin_nanl", B_NANL, BF_CALL, 1, "long double (const char *)" },
    { "__builtin_isnan", B_ISNAN, BF_CALL, 1, "int (real-floating)" },
    { "__builtin_isinf", B_ISINF, BF_CALL, 1, "int (real-floating)" },
    { "__builtin_isfinite", B_ISFINITE, BF_CALL, 1, "int (real-floating)" },
    { "__builtin_isnormal", B_ISNORMAL, BF_CALL, 1, "int (real-floating)" },
    { "__builtin_signbit", B_SIGNBIT, BF_CALL, 1, "int (real-floating)" },
    { "__builtin_fpclassify", B_FPCLASSIFY, BF_CALL, 6,
      "int (int, int, int, int, int, real-floating)" },
    { "__builtin_clz", B_CLZ, BF_CALL, 1, "int (unsigned int)" },
    { "__builtin_clzl", B_CLZL, BF_CALL, 1, "int (unsigned long)" },
    { "__builtin_clzll", B_CLZLL, BF_CALL, 1, "int (unsigned long long)" },
    { "__builtin_ctz", B_CTZ, BF_CALL, 1, "int (unsigned int)" },
    { "__builtin_ctzl", B_CTZL, BF_CALL, 1, "int (unsigned long)" },
    { "__builtin_ctzll", B_CTZLL, BF_CALL, 1, "int (unsigned long long)" },
    { "__builtin_bswap16", B_BSWAP16, BF_CALL, 1, "unsigned short (unsigned short)" },
    { "__builtin_bswap32", B_BSWAP32, BF_CALL, 1, "unsigned int (unsigned int)" },
    { "__builtin_bswap64", B_BSWAP64, BF_CALL, 1, "unsigned long (unsigned long)" },
    { "__builtin_memcpy", B_MEMCPY, BF_CALL, 3,
      "void *(void *, const void *, unsigned long)" },
    { "__builtin_add_overflow", B_ADD_OVERFLOW, BF_CALL, 3,
      "_Bool (integer, integer, pointer to integer)" },
    { "__builtin_sub_overflow", B_SUB_OVERFLOW, BF_CALL, 3,
      "_Bool (integer, integer, pointer to integer)" },
    { "__builtin_mul_overflow", B_MUL_OVERFLOW, BF_CALL, 3,
      "_Bool (integer, integer, pointer to integer)" },
    { "__builtin_unreachable", B_UNREACHABLE, BF_CALL, 0, "void (void), noreturn" },
    { "__builtin_trap", B_TRAP, BF_CALL, 0, "void (void), noreturn" },
    { "__builtin_thread_pointer", B_THREAD_POINTER, BF_CALL, 0, "void *(void)" },
    { "__atomic_load_n", B_ATOMIC_LOAD_N, BF_CALL, 2, "T (T *, order)" },
    { "__atomic_store_n", B_ATOMIC_STORE_N, BF_CALL, 3, "void (T *, T, order)" },
    { "__atomic_exchange_n", B_ATOMIC_EXCHANGE_N, BF_CALL, 3, "T (T *, T, order)" },
    { "__atomic_compare_exchange_n", B_ATOMIC_COMPARE_EXCHANGE_N, BF_CALL, 6,
      "_Bool (T *, T *, T, _Bool, order, order)" },
    { "__atomic_add_fetch", B_ATOMIC_ADD_FETCH, BF_CALL, 3, "T (T *, T, order)" },
    { "__atomic_sub_fetch", B_ATOMIC_SUB_FETCH, BF_CALL, 3, "T (T *, T, order)" }
};

_Static_assert(sizeof table / sizeof table[0] == B_COUNT, "one table entry per builtin");

const struct builtin_info *builtin_info(unsigned id)
{
    return id < B_COUNT ? &table[id] : NULL;
}

static struct decl *builtin_decl(struct parser *p, const char *name, int kind,
                                 struct type *type)
{
    struct decl *d = cc_alloc(p, sizeof *d);

    if (d == NULL)
        return NULL;
    d->name = pp_intern(p->pp, name, strlen(name));
    if (d->name == NULL)
        return NULL;
    d->kind = (unsigned char)kind;
    d->type = type;
    d->file = "<built-in>";
    d->builtin = 1;
    return d;
}

/* Marks the builtin names and declares __builtin_va_list in the file scope. */
int builtins_init(struct parser *p)
{
    static const char *const members[] = {
        "gp_offset", "fp_offset", "overflow_arg_area", "reg_save_area"
    };
    struct decl *list = NULL, **tail = &list, *td;
    struct type *uint, *vptr, *rec, *arr;
    struct tag *tag;
    struct node *one;
    unsigned i;

    for (i = 0; i < B_COUNT; i++) {
        struct ident *id;

        if (table[i].id != i)
            return -1;
        id = pp_intern(p->pp, table[i].name, strlen(table[i].name));
        if (id == NULL)
            return -1;
        id->keyword = KW_BUILTIN;
    }
    tag = cc_alloc(p, sizeof *tag);
    uint = new_type(p, TY_UINT, NULL);
    vptr = derive(p, TY_POINTER, new_type(p, TY_VOID, NULL), NULL);
    one = new_node(p, N_INT, NULL);
    if (tag == NULL || uint == NULL || vptr == NULL || one == NULL)
        return -1;
    tag->kind = TY_STRUCT;
    tag->name = pp_intern(p->pp, "__va_list_tag", 13);
    tag->file = tag->def_file = "<built-in>";
    tag->defined = 1;
    for (i = 0; i < 4; i++) {
        struct decl *m = builtin_decl(p, members[i], D_MEMBER, i < 2 ? uint : vptr);

        if (m == NULL)
            return -1;
        *tail = m;
        tail = &m->next;
    }
    tag->members = list;
    p->va_list_tag = tag;
    rec = new_type(p, TY_STRUCT, NULL);
    one->type = uint;
    one->ival = 1;
    one->file = "<built-in>";
    arr = derive(p, TY_ARRAY, rec, NULL);
    if (rec == NULL || arr == NULL)
        return -1;
    rec->tag = tag;
    arr->size = one;
    td = builtin_decl(p, "__builtin_va_list", D_TYPEDEF, arr);
    if (td == NULL)
        return -1;
    td->storage = SC_TYPEDEF;
    bind_ordinary(p, td);
    return 0;
}

static const struct builtin_info *find(const struct tok *t)
{
    unsigned i;

    for (i = 0; i < B_COUNT; i++) {
        if (strlen(table[i].name) == t->len && memcmp(table[i].name, t->text, t->len) == 0)
            return &table[i];
    }
    return NULL;
}

/* offsetof's member-designator: identifier { . identifier | [ expression ] } */
static int member_designator(struct parser *p, struct node *n)
{
    struct node *tail = NULL;
    int first = 1;

    for (;;) {
        struct tok *at = peek(p, 0);
        struct node *d;
        char buf[48];

        if (first || accept(p, P_DOT)) {
            struct tok *name = peek(p, 0);

            if (name->kind != TK_IDENT || name->id->keyword != KW_NONE) {
                syntax(p, name, "expected a member name before %s",
                       tok_spell(name, buf, sizeof buf));
                return -1;
            }
            (void)next(p);
            d = new_node(p, N_DESIG, name);
            if (d == NULL)
                return -1;
            d->name = name->id;
        } else if (accept(p, P_LBRACKET)) {
            d = new_node(p, N_DESIG, at);
            if (d == NULL)
                return -1;
            d->a = parse_expr(p);
            if (d->a == NULL || expect(p, P_RBRACKET, "']'") < 0)
                return -1;
            d->depth = d->a->depth + 1u;
            if (d->depth > n->depth)
                n->depth = d->depth; /* parse_builtin adds the builtin's own level */
        } else {
            return 0;
        }
        first = 0;
        (void)node_list_append(&n->b, &tail, d);
    }
}

/* A builtin call; at the builtin's name. */
struct node *parse_builtin(struct parser *p)
{
    struct tok *name = next(p);
    const struct builtin_info *bi = find(name);
    struct node *n = new_node(p, N_BUILTIN, name), *tail = NULL;
    unsigned count = 0, depth = 0;
    char buf[48];

    if (n == NULL || bi == NULL)
        return NULL;
    n->builtin = bi->id;
    n->name = name->id;
    if (!is_punct(p, P_LPAREN)) {
        syntax(p, peek(p, 0), "%s must be called", tok_spell(name, buf, sizeof buf));
        return NULL;
    }
    (void)next(p);
    if (bi->form == BF_OFFSETOF) {
        n->type = parse_type_name(p, NULL);
        n->depth = 0;
        if (n->type == NULL || expect(p, P_COMMA, "','") < 0 || member_designator(p, n) < 0)
            return NULL;
        depth = n->type->depth > n->depth ? n->type->depth : n->depth;
    } else if (!is_punct(p, P_RPAREN)) {
        do {
            struct node *arg;

            if (bi->form == BF_VA_ARG && count == 1) {
                n->type = parse_type_name(p, NULL);
                if (n->type == NULL)
                    return NULL;
                if (n->type->depth > depth)
                    depth = n->type->depth;
                count++;
                break;
            }
            arg = parse_assign(p);
            if (arg == NULL)
                return NULL;
            if (arg->depth > depth)
                depth = arg->depth;
            (void)node_list_append(&n->a, &tail, arg);
            count++;
        } while (count <= bi->nargs && accept(p, P_COMMA));
        if (bi->form == BF_OFFSETOF)
            count = 2;
    }
    if (bi->form != BF_OFFSETOF && count != bi->nargs) {
        syntax(p, name, "%s takes %u argument%s", tok_spell(name, buf, sizeof buf),
               (unsigned)bi->nargs, bi->nargs == 1 ? "" : "s");
        return NULL;
    }
    if (expect(p, P_RPAREN, "')'") < 0)
        return NULL;
    if (depth + 1u > CC_MAX_TREE_DEPTH) {
        syntax(p, name, "expression too complex (limit %u levels)", CC_MAX_TREE_DEPTH);
        return NULL;
    }
    n->depth = depth + 1u;
    return n;
}
