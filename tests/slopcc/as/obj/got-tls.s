# _GLOBAL_OFFSET_TABLE_ with a TLS operator is an ordinary thread-local symbol.
	.text
	movl	%fs:_GLOBAL_OFFSET_TABLE_@tpoff, %eax
	movq	$_GLOBAL_OFFSET_TABLE_@tpoff, %rax
	movq	_GLOBAL_OFFSET_TABLE_@gottpoff(%rip), %rax
	.data
	.quad	_GLOBAL_OFFSET_TABLE_@dtpoff
