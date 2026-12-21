# A symbol set to one that only later becomes a constant: GNU as writes relocations to symbol 0
	.set	before, 0x1234
	x0 = before
	lea	x0(%rip), %rax
	x = k
	.Ly = k+4
	.globl	gx
	.set	gx, x
	.set	k, 0x1234
	lea	x(%rip), %rax
	mov	.Ly(%rip), %rax
	movb	$7, x-4(%rip)
	call	*gx(%rip)
	lea	k(%rip), %rax
	movl	$x, %eax
	.quad	x
	.skip	x
