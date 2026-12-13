# .fill values that do not fit the bytes written (GNU as writes the low bytes of at most
# 4 and says nothing; slopas refuses, D-142 choice 4)
	.fill	1, 1, 300
	.fill	1, 2, -32769
	.fill	1, 4, 0x100000000
	.fill	1, 8, 0x1122334455667788
	.fill	2, 0, 1
	.fill	1, 1, -129
