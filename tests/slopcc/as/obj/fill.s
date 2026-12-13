# .fill: the value is written in at most 4 bytes, little-endian, then zeros up to the size
	.data
	.fill	1, 8, 0x55667788
	.fill	2, 3, -1
	.fill	1, 1, -128
	.fill	1, 1, 255
	.fill	1, 2, 0xffff
	.fill	1, 4, -0x80000000
	.fill	1, 5, 0xffffffff
	.fill	1, 8, -2
	.fill	1, 6, -3
	.fill	3, 1, 0
	.fill	0, 4, 0x12345678
