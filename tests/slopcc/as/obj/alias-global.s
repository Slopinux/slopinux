# A global or weak .set alias is relocated against the alias itself, and a local alias of
# such an alias is local again (as GNU as).
	.globl	ag
	.set	ag, g
	.weak	aw
	.set	aw, g
	.set	al, g
	.globl	ag2
	.set	ag2, al
	.set	al3, ag
	call	ag
	call	aw
	call	ag2
	call	al3
	jmp	ag
	jmp	al3
	movq	ag(%rip), %rax
	.globl	g
g:	ret
	.data
	.quad	ag
	.quad	aw
	.quad	ag2
	.quad	al3
