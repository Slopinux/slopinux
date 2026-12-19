/* A literal with a prefix that macro replacement puts directly after a '$' is refused like
   $L"x" written directly (D-201). White space around an empty argument or macro inside
   another macro is not seen, so the last three are refused too; GCC writes "a $56". */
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
PAIR(a,)$N
G(a EMPTY(1))$N
G(a)LAST()
