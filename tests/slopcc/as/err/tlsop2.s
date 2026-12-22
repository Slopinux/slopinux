# TLS relocation operators in expressions, data and symbol directives
1:
	.quad	x@tpoff
	.long	x@tpoff
	.long	x@dtpoff
	.quad	x@gottpoff
	.set	y, x@tpoff
	.size	x, x@tpoff
	.zero	x@tpoff
	.set	five, 5
	movl	%fs:five@tpoff, %eax
	movl	%fs:x@tpoff-y, %eax
	movl	%fs:y+x@tpoff, %eax
	movl	%fs:-x@tpoff, %eax
	movl	%fs:5-x@tpoff, %eax
	movl	%fs:x@tpoff*2, %eax
	movl	%fs:x@TPOFF, %eax
	movl	%fs:1b@tpoff, %eax
	movl	%fs:.@tpoff, %eax
	movl	%fs:x@, %eax
	movl	%fs:x+4@tpoff, %eax
