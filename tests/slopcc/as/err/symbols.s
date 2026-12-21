# Symbol errors found while reading the input
f:
f:
	.set	a, a
	.set	b, c
	.set	c, b
	.quad	b
	.set	d, .Lx - e
	.globl	g
	.local	g
	.size	f, 1
	.size	f, 2
	.weak	f
	.local	h
	.comm	h, 4, 4
	.comm	h, 4, 4
	.globl	k
	.local	k
	jmp	1f
