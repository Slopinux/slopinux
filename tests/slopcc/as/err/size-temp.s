# The .size of a .L label that is not written must have a value all the same
	.size	.Ly, .-.Ly
	.section	.rodata.cst8,"aM",@progbits,8
	.quad	0
.Ly:	.quad	1
