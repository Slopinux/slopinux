# lock needs a read-modify-write instruction with a memory destination (SDM, LOCK)
	lock	movl	$1, (%rax)
	lock	addl	(%rax), %eax
	lock	addl	$1, %eax
	lock	cmpl	$1, (%rax)
	lock	testl	$1, (%rax)
	lock	xchgl	%ecx, %eax
	lock	cmpxchgl %ecx, %edx
	lock	xaddl	%ecx, %edx
	lock	btl	$1, (%rax)
	lock	shll	$1, (%rax)
	lock	imull	(%rax), %ecx
	lock	nop
	lock	jmp	f
	lock	rep movsb
	lock	lock addl $1, (%rax)
	rep	lock addl $1, (%rax)
	lock
	cmpxchgl (%rax), %ecx
	xaddl	(%rax), %ecx
