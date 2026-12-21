# The same with a constant.
	.text
	movl	$_GLOBAL_OFFSET_TABLE_, %eax
	movabsq	$_GLOBAL_OFFSET_TABLE_, %rax
	mov	_GLOBAL_OFFSET_TABLE_(%rax), %rax
	.set	_GLOBAL_OFFSET_TABLE_, 64
