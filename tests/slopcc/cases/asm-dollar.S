/* Assembly source (the name ends in .S, D-201): a '$' directly before a name or number is
   a token of its own and the name is macro-replaced, with no space in between. */
#define N 56
#define L 56L
#define SUM 1 + 2
#define EMPTY
#define DIRECT $N
#define F(x) $x
#define ID(x) x
#define STR(x) #x
#define LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_ 7
number: mov $N, %eax
suffix: mov $L, %eax
tokens: mov $SUM, %eax
empty: mov $EMPTY, %eax
plain: mov $nomacro, %eax
digits: mov $134, %edi; and $-16, %rsp; mov $(N), %eax
body: DIRECT, F(N), F(nomacro), F(12)
argument: ID($N), ID(ID($N)), F($N)
string: STR($N) STR( $N ) "$N"
function: $ID(N), $ID(nomacro)
command line: V
twice: $$N $$ $$1
spaced: $ N $ 1 $
splice: $\
N
line: $__LINE__
long: $LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_LONG_NAME_
long plain: $long_name_long_name_long_name_long_name_long_name_long_name_long_name_long_name_long_name_long_name_long_name_long_name_long_name
#ifdef never
a$b x$ 1$
#endif
