# Instructions and operands outside the supported set
	bogus	%rax
	lock addl	$1, (%rax)
	repne scasb
	rep	addl	$1, %eax
	movq	%fs:0, %rax
	movq	(%eax), %rax
	movq	(%rax,%rsp), %rax
	movq	8(%rip,%rax), %rax
	movb	%ah, %sil
	addq	$1, %rax, %rbx
	movb	$300, %al
	movl	%eax, %rax
	movl	$1, (%rax), %eax
	mov	$1, (%rax)
	movq	$1, %xmm0
	addq	$x@PLT, %rax
	jmp	%rax
	call	*$1
	movq	(%rax,%rbx,3), %rax
	fadd	%st(8), %st
