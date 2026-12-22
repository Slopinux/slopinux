# A .L label and its alias both named, the label first; and the same with `=`.
	.section	.tdata,"awT",@progbits
.Lq:	.long	1, 2
	.text
	movl	%fs:.Lq@tpoff, %eax
	movl	%fs:x@tpoff, %eax
	.section	.rodata.cst8,"aM",@progbits,8
.Lm:	.quad	1
	.set	m, .Lm
.Ln:	.quad	1
.Leq = .Ln
	.text
	lea	.Ln(%rip), %rax
	lea	.Leq(%rip), %rax
	lea	.Lm(%rip), %rax
	lea	m(%rip), %rax
	.set	x, .Lq
