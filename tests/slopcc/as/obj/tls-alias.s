# .set aliases of thread-local labels: the relocation names the alias, whose value has the
# offset of the .set (it must not be added to the addend too), and only the alias is written.
# A jump inside the section needs no operator.
	.section	.tdata,"awT",@progbits
	.long	1
.Lq:	.long	2, 3
y:	.quad	4, 5
z:	jmp	z
	jmp	zz
	jne	.Lq
	.set	zz, z+1
	.set	x, .Lq
	.set	x4, .Lq+4
	.set	yy, y+4
	.set	.Ly, y+8
	.globl	g
	.set	g, y+4
	.text
	movl	%fs:x@tpoff, %eax
	movl	%fs:x4@tpoff, %eax
	movl	%fs:yy@tpoff, %eax
	movl	%fs:yy@tpoff+4, %eax
	movq	$yy@tpoff, %rax
	movq	%fs:.Ly@tpoff-8, %rax
	movq	yy@gottpoff(%rip), %rax
	movq	.Ly@gottpoff(%rip), %rax
	movl	%fs:g@tpoff+4, %eax
	.data
	.quad	yy@dtpoff, yy@dtpoff+4, x4@dtpoff
