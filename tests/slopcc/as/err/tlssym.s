# symbols that do not agree with how they are used, found after the last line
	.data
plain:	.long	1
	.local	lcomm
	.comm	lcomm, 4, 4
	.comm	common, 4, 4
	.type	func, @function
	.section	.tbss,"awT",@nobits
tls:	.zero	4
	.type	tfunc, @function
tfunc:	.zero	4
1:	.zero	4
	.set	alias, tls
	.text
	movl	%fs:plain@tpoff, %eax
	movq	plain@gottpoff(%rip), %rax
	movl	%fs:lcomm@tpoff, %eax
	movl	%fs:common@tpoff, %eax
	movl	%fs:func@tpoff, %eax
	movl	%fs:tfunc@tpoff, %eax
	movl	%fs:later@tpoff, %eax
	movl	%fs:.Lnone@tpoff, %eax
	movl	tls(%rip), %eax
	movl	alias, %eax
	movl	$1b, %eax
	jmp	tls
	.data
	.quad	tls
	.quad	plain@dtpoff
	.section	.tdata,"awT"
own:	.long	0
	movq	own@gottpoff(%rip), %rax
	.set	later, 5
