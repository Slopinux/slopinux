/* A source of the comparison's negative test (tests/slopcc/libc_compare_test.py). GCC
 * compiles it as it is; slopcc compiles it with one MUT_ macro defined per case, which
 * makes one difference the comparison must report. No program links this object. */
#ifdef MUT_DATA
int bc_init = 2;
#else
int bc_init = 1;
#endif
int bc_a;
int bc_b;
#ifdef MUT_RELOC
int *bc_ptr = &bc_b;
#else
int *bc_ptr = &bc_a;
#endif
const char *bc_name = "alpha";
#ifdef MUT_SIZE
int bc_table[5];
#else
int bc_table[4];
#endif
#ifdef MUT_BIND
static int bc_flag;
#else
int bc_flag;
#endif
#ifdef MUT_UNDEF
int bc_missing(void);
#endif

#ifdef MUT_LOCAL
static int bc_helper2(int x)
#else
static int bc_helper(int x)
#endif
{
    return x * 3 + bc_init;
}

#ifdef MUT_LOCAL
int (*bc_fp)(int) = bc_helper2;
#else
int (*bc_fp)(int) = bc_helper;
#endif

int bc_one(int x)
{
#ifdef MUT_STATIC
    static int calls[3];
#else
    static int calls[2];
#endif
#ifdef MUT_CONST
    static const int extra[3] = {5, 6, 7};
    x += extra[x & 1];
#endif
#ifdef MUT_UNDEF
    x += bc_missing();
#endif
    calls[x & 1]++;
    return bc_fp(x) + bc_flag + bc_table[x & 3] + *bc_ptr + bc_b;
}
