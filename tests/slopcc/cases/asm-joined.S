/* A '$' that macro replacement puts directly after a name or number is refused like the
   same text written directly (D-214); GCC writes a$56, 1$56, 56$56 and so on. */
#define G(x) x
#define N 56
#define D $N
#define NAME L2
#define L2 a
#define EMPTY(x)
#define AFTER(x) G(a)x
#define CAT(x, y) x ## y
G(a)$N
G(1)$N
G(N)$N
G(0x1fUL)$N
G(a)$1
G(a)$
G(a)$$N
G(a )$N G(a) $N
G(a)D
G(a)G($N)
AFTER( $N)
G(G(NAME))$N
G(a)EMPTY(1)$N
CAT(a, b)$N
CAT(1, 2)$N
CAT(, a)$N
G(a
)$N
G(__LINE__)$N
$N G(b)$N
