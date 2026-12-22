# Every expression operator at the 64-bit edges, against GNU as: >> is a logical shift,
# / and % are signed, overflow wraps.
	.data
	.quad -8 >> 1
	.quad (-1) >> 60
	.quad -1 >> 63
	.quad 0x8000000000000000 >> 63
	.quad 0x8000000000000000 >> 1
	.quad 0x7fffffffffffffff >> 62
	.quad 1 << 63
	.quad -1 << 63
	.quad 3 << 62
	.quad -7 / 2
	.quad 7 / -2
	.quad -7 % 2
	.quad 7 % -2
	.quad -7 % -2
	.quad 7 % 3
	.quad 0x8000000000000000 / -1
	.quad 0x8000000000000000 % -1
	.quad 0x8000000000000000 / 2
	.quad 0x8000000000000000 % 3
	.quad 0xffffffffffffffff / 2
	.quad 0xffffffffffffffff % 10
	.quad -0x8000000000000000
	.quad - -1
	.quad ~0
	.quad ~0x8000000000000000
	.quad 0x7fffffffffffffff + 1
	.quad 0x8000000000000000 - 1
	.quad 0x8000000000000000 * 2
	.quad 0xffffffff * 0xffffffff
	.quad -1 * -1
	.quad 0xffffffffffffffff | 0
	.quad 0x8000000000000000 & -1
	.quad 0x8000000000000000 ^ -1
	.quad +-5
	.quad 18446744073709551615
	.quad -18446744073709551615
	.quad 0x8000000000000000 >> 0
	.quad 5 >> 0
b:	.zero 24
c:	.quad -(b - c)
	.quad -(c - b)
	.quad -(b - c) % 7
