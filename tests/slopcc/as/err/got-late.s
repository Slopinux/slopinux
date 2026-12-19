# _GLOBAL_OFFSET_TABLE_ defined after an instruction uses it: GNU as has already made it special.
	.text
	lea	_GLOBAL_OFFSET_TABLE_(%rip), %rbx
	movq	$_GLOBAL_OFFSET_TABLE_, %rax
	.data
_GLOBAL_OFFSET_TABLE_:
	.quad	1
