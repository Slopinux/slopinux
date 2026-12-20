# integer suffixes other than one L
	.quad	11l
	.quad	11U
	.quad	11UL
	.quad	11LL
	.quad	11Lx
	.quad	11L2
	.quad	0xL
# a scale factor is no expression and takes no suffix (D-142 choice 34)
	movq	(%rax,%rax,8L), %rax
