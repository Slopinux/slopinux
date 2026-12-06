#define ONE 1
#define DEF defined(ONE)
#define EMPTY
#define F(x) x
#if 1 + 2 * 3 == 7 && (1 + 2) * 3 == 9 && 7 / 2 == 3 && -7 / 2 == -3 && -7 % 2 == -1
ok1
#endif
#if (-1 < 0u) == 0 && -1 < 0 && ~0u == 18446744073709551615u && (0u - 1) == 0xffffffffffffffff
ok2
#endif
#if defined ONE && defined(ONE) && !defined TWO && DEF && F(1) && ONE EMPTY == 1
ok3
#endif
#if 'a' == 97 && '\377' < 0 && '\x7f' == 127 && '\n' == 10 && '\0' == 0 && '\'' == 39 && '"' == 34
ok4
#endif
#if 0x7fffffffffffffff > 0 && 0xffffffffffffffff == -1 && 18446744073709551615u == -1 && 010 == 8
ok5
#endif
#if (1 << 62) == 4611686018427387904 && (-8 >> 1) == -4 && (0xf0u >> 4) == 15 && 1ull << 63 > 0
ok6
#endif
#if 0 && (1 / 0) || 1 || 1 / 0
ok7
#endif
#if (2 || 1 / 0) ? 3 : 1 / 0
ok8
#endif
#if 0 ? (1, 2) : 1
ok9
#endif
#if undefined_name == 0 && sizeof == 0 && (2 ? -1 : 0u) > 0 && (1 ? -1 : 0) < 0
ok10
#endif
#if -9223372036854775807 - 1 < 0 && 9223372036854775807 > 0 && 1L == 1 && 1lu && 1ULL && 0
no
#else
ok11
#endif
#if (3 & 5) == 1 && (3 ^ 5) == 6 && (3 | 5) == 7 && !0 == 1 && ~0 == -1 && +1 == 1
ok12
#endif
