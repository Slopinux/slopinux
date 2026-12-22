# %fs: only as an override on a memory operand whose symbol, if any, has @tpoff
	movq	%gs:0, %rax
	movq	%fs, %rax
	movw	%ax, %fs
	pushq	%fs
	movq	%rax:0, %rax
	movq	%fs:, %rax
	movq	%fs:%rax, %rax
	movq	%fs:$1, %rax
	movq	%fs:x, %rax
	movq	%fs:x(%rip), %rax
	movq	%fs:0(%rip), %rax
	movq	%fs:x@gottpoff(%rip), %rax
	leaq	%fs:0, %rax
	leaq	%fs:x@tpoff(%rax), %rax
	jmp	%fs:0
	call	*%fs:*8
	movq	%fs:(%eax), %rax
	movq	%es:0, %rax
	movq	%fsx:0, %rax
