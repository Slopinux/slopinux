# _GLOBAL_OFFSET_TABLE_ where GNU as writes R_X86_64_GOTPC32 or R_X86_64_GOTPC64 (D-142 choice 35)
	.text
	lea	_GLOBAL_OFFSET_TABLE_(%rip), %rbx
	lea	_GLOBAL_OFFSET_TABLE_+4(%rip), %rbx
	movabsq	$_GLOBAL_OFFSET_TABLE_, %rax
	movq	$_GLOBAL_OFFSET_TABLE_, %rax
	movl	$_GLOBAL_OFFSET_TABLE_, %eax
	mov	_GLOBAL_OFFSET_TABLE_(%rax), %rax
	mov	_GLOBAL_OFFSET_TABLE_, %eax
	call	*_GLOBAL_OFFSET_TABLE_(%rip)
	call	_GLOBAL_OFFSET_TABLE_+4
	jmp	_GLOBAL_OFFSET_TABLE_+4
	lea	.Lg(%rip), %rbx
	call	.Lg4
	.data
	.quad	_GLOBAL_OFFSET_TABLE_
	.long	_GLOBAL_OFFSET_TABLE_+4
	.quad	.Lg
	.set	.Lg, _GLOBAL_OFFSET_TABLE_
	.set	.Lg4, _GLOBAL_OFFSET_TABLE_+4
