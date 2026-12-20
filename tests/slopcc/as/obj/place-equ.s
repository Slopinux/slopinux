# With `=` as with .set, the new symbol has its place in the symbol table before the ones of the
# expression, also where these are first named there.
	.La = b
	.globl	.La
	.globl	b
b:	nop
	.Lc = d
	.weak	.Lc
	.weak	d
d:	nop
	.Lt = t+4
	.Lm = m+4
e = f+1
	.section	.tdata,"awT",@progbits
t:	.quad	1
	.section	.rodata.cst8,"aM",@progbits,8
m:	.quad	1
	.text
	movq	%fs:.Lt@tpoff, %rax
	lea	.Lm(%rip), %rax
f:	nop
