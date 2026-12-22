# A local .set alias of a global or weak label is a local symbol: references through it
# are resolved in the section or relocated against the section symbol, as GNU as does.
	.set	al, g
	.set	alw, w
	.set	al4, g+4
	.set	ald, gd
	call	al
	call	al4
	movl	al(%rip), %eax
	movq	$al, %rax
	movl	ald(%rip), %eax
	call	alw
	jmp	al
	je	alw
	.globl	g
g:	ret
	.weak	w
w:	ret
	call	al
	.quad	al
	.long	al - .
	.data
	.globl	gd
gd:	.quad	al
	.quad	ald
