# TLS operators on aliases: one that is itself a function, and one of a plain label.
	.section	.tdata,"awT",@progbits
y:	.quad	1
	.type	f, @function
	.set	f, y
	.data
p:	.quad	1
	.set	.Lp, p+4
	.text
	movl	%fs:f@tpoff, %eax
	movq	f@gottpoff(%rip), %rax
	movl	%fs:.Lp@tpoff, %eax
	movl	%fs:y@tpoff, %eax
# without an operator, only a jump may name a label of its own thread-local section
	.section	.tdata,"awT",@progbits
	jmp	y
	call	y
	lea	y(%rip), %rax
