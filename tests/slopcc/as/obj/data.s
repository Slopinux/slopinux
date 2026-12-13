# Data directives and string escapes.
	.data
	.byte	0, 1, 255, -1, -128
	.value	-1, 65535
	.short	0x1234
	.word	2
	.long	-1, 0xffffffff, -2147483648
	.int	7
	.quad	-1, 0x7fffffffffffffff, -9223372036854775808
	.quad	1 + 2 * 3 - (8 / 2) % 3, 1 << 40, ~0, -(-5), 0x10 | 0x01, 6 & 3, 6 ^ 3, 017, 0b101
	.zero	3
	.skip	2
	.space	2, 0x41
	.fill	2, 4, 0x11223344
	.fill	1, 8, 0x55
	.fill	3, 1
	.string	"tab\there\n\r\b\f\\\"\101\0"
	.asciz	"z"
	.ascii	"no nul", "two"
	.ascii	"\x41\x4a\x7f\1\12"
	.base64	"SGVsbG8="
	.uleb128	0, 127, 128, 624485, 0xffffffffffffffff
	.sleb128	0, 63, 64, -1, -64, -65, -123456
	.balign	8
	.byte	9
	.p2align	3, 0xaa
	.byte	9
	.align	4, 0x55
	.p2align	4,,3
	.byte	10
