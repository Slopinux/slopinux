# _GLOBAL_OFFSET_TABLE_ as a local label of the file, defined before its uses: no special name.
	.data
	.quad	1
_GLOBAL_OFFSET_TABLE_:
	.quad	_GLOBAL_OFFSET_TABLE_
	.long	_GLOBAL_OFFSET_TABLE_+4
	.text
	lea	_GLOBAL_OFFSET_TABLE_(%rip), %rbx
	movq	$_GLOBAL_OFFSET_TABLE_, %rax
	movl	_GLOBAL_OFFSET_TABLE_(%rax), %eax
