/* A literal with a prefix that macro replacement puts directly after a '$' is refused like
   $L"x" written directly (D-214). For the cases with an intervening empty argument
   or macro that separates the two, see asm-apart.S. */
#define G(x) x
#define N 56
#define LS L"x"
#define EMPTY(x)
#define PAIR(x, y) x y
#define LAST(x) x $N
$LS
$G(LS)
G($)LS
G($)L"x"
$G(L'a')
$G(u"x")
$G(u'a')
$G(U"x")
$G(U'a')
$G(u8"x")
$EMPTY(1)LS
