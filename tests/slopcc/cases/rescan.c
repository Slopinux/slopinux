#define AA BB
#define BB AA
#define lparen (
#define call(f) f lparen 1)
#define one(x) [x]
#define NEST(x) x NEST
AA BB call(one) one lparen 2) NEST(NEST(3))
#define LATER(x) x
#define NAME LATER
NAME(4) NAME (5)
