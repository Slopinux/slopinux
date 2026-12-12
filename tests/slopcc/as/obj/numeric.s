# Numeric local labels, `.`, and expressions with labels.
	.text
1:	nop
	jmp	1b
	jmp	1f
1:	nop
	jmp	1b
2:
	.long	2b - 1b
	.long	. - 1b
	.set	here, .
	.quad	here
	.long	3f - 2b
3:	ret
