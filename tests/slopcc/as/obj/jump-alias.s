# A jump is resolved in its own section unless the symbol it names is weak; the binding of the
# label behind a .set alias does not matter.
	.weak	v
	.globl	g, gg
	.weak	w
v:	nop
	.set	g, v
	.set	gg, g
	.set	l, v
	.set	w, l
	.set	gw, w
	.globl	gw
	jmp	g
	je	g+1
	jmp	gg
	jmp	l
	jmp	gw
	jne	late
	jmp	v
	jmp	w
	je	w
	.globl	late
	.set	late, v
