/* What stays refused in assembly source (D-201); GCC accepts the first eight lines. */
#define N 56
#define P(x) $ ## x
a$b
a$
1$
x$N
1$N
$N$N
P(N)
$L"x"
#if $N
#endif
#if 0
#elif $1
#endif
#define $x 1
#undef $x
#ifdef $x
#endif
