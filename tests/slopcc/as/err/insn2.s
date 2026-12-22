# Instructions GNU as refuses (continued from insn.s): jmpq with a direct target, and a
# negative count for the shifts of more than a byte, shld, shrd, bt* and the SSE shifts.
	jmpq	foo
	jmpq	.+0x10
	shlw	$-1, %ax
	sarl	$-128, (%rax)
	shrq	$-1, %rax
	rolq	$-1, %rax
	shldl	$-1, %eax, %ecx
	shrdq	$-128, %rax, %rcx
	btl	$-1, %ecx
	btsq	$-1, (%rax)
	psrlw	$-1, %xmm1
	pslldq	$-128, %xmm1
	rep bsrl	%eax, %eax
