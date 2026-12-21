/* Accepted neighbours of the asm-joined cases: white space stands between the two tokens,
   or the token before the '$' is neither a name nor a number (D-214). */
#define G(x) x
#define N 56
#define D $N
#define LS L"x"
#define EMPTY(x)
#define PAIR(x, y) x y
#define LAST(x) x $N
nested: PAIR(a,)$N, G(a EMPTY(1))$N, G(a)LAST()
name: G(a) $N, G(1) D, G(a)/**/$N, G(N) G($N)
empty: a EMPTY(1)$N, G(a) EMPTY( 1 )$N, 1 EMPTY()EMPTY()$N, G(b EMPTY(1)$N), $ EMPTY()LS
pair: PAIR(a, $N), PAIR(mov, $1)
other: G("a")$N, G('a')$N, G(+)$N, (G($N))G()$N
literal: $ LS, $ G(LS), $G("x"), $G('a')
next line: G(a)
$N
