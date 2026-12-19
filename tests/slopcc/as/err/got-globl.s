# A global label with the name is as special as an undefined one.
	.data
	.globl	_GLOBAL_OFFSET_TABLE_
_GLOBAL_OFFSET_TABLE_:
	.quad	1
	.quad	_GLOBAL_OFFSET_TABLE_
	.text
	lea	_GLOBAL_OFFSET_TABLE_(%rip), %rbx
