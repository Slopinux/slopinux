# A .local common symbol counts as a label for a call: PC32 through an alias that is made
# global or weak only later.
	.local	c
	.comm	c, 16, 8
	.set	g, c
	.set	w, g
	.set	o, c+8
	call	c
	call	g
	call	w
	call	o
	.globl	g
	.weak	w
	.globl	o
	call	g
	call	w
	.set	e, d
	call	e
	.local	d
	.comm	d, 4, 4
	.globl	e
