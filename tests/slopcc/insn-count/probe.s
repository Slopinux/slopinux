# The instruction-counting plugin's probe (make qemu-insn-count-test; 14l,
# docs/slopcc/README.md §18): a static program whose executed instructions are known.
# Without arguments: 1 + 2 * 1000 + 2 + 3 = 2006 instructions (a loop of 1000 dec/jnz
# pairs, the test of argc, then exit(0)); with any argument 4 more: three set-up
# instructions and a rep movsb of 100 bytes, which counts as one instruction.
	.text
	.globl	_start
_start:
	movl	$1000, %ecx
1:
	decl	%ecx
	jnz	1b
	cmpq	$1, (%rsp)
	je	2f
	leaq	src(%rip), %rsi
	leaq	dst(%rip), %rdi
	movl	$100, %ecx
	rep movsb
2:
	movl	$60, %eax
	xorl	%edi, %edi
	syscall
	.data
src:
	.fill	100, 1, 7
	.bss
dst:
	.zero	100
	.section	.note.GNU-stack,"",@progbits
