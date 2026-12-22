# An address in %fs takes @tpoff and no other operator.
	movq	%fs:x@dtpoff(%rax), %rax
	movq	%fs:x@gottpoff(%rax), %rax
	movq	%fs:x@gottpoff(%rip), %rax
	movq	%fs:x@dtpoff, %rax
	movq	%fs:x(%rax), %rax
