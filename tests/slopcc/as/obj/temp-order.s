# The place of .L symbols and numeric labels in the symbol table: at the first directive that
# names one, at the first .set with it on either side (first the new symbol, then its
# target), or else at the first relocation that names it.
	.text
	movl	%fs:.Lused1@tpoff, %eax
	movl	%fs:.Lused2@tpoff, %eax
	movl	%fs:.Ltyped@tpoff, %eax
	movl	%fs:x@tpoff, %eax
	movl	%fs:.Ltarget@tpoff, %eax
	movl	%fs:.Lalias@tpoff, %eax
	movl	%fs:.Ltarget2@tpoff, %eax
	lea	1f(%rip), %rax
	.type	.Ltyped, @object
	.section	.tdata,"awT",@progbits
	.set	x, .Ltarget
.Lused2:	.long	1
.Lused1:	.long	1
plain:	.long	1
.Ltarget:	.long	1
.Ltarget2:	.long	1
.Ltyped:	.long	1
	.set	.Lalias, .Ltarget2
	.section	.rodata.cst8,"aM",@progbits,8
	.quad	.+1
1:	.quad	1
last:	.quad	.Lm+1
.Lm:	.quad	1
	.data
	.quad	.Lused1@dtpoff
