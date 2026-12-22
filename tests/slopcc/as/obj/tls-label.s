# the symbols of an operand: those before the first TLS operator, _GLOBAL_OFFSET_TABLE_,
# then the one with the operator; unused and undefined thread-local names
	movl	$first, %fs:second@tpoff
	movq	third@gottpoff(%rip), %rax
	movl	third(%rip), %ecx
	.globl	fourth
	.hidden	fifth
	movb	%fs:fifth@tpoff, %al
