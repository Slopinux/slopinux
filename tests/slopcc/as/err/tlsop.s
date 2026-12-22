# TLS relocation operators: other models, and @tpoff and @gottpoff out of place
	leaq	x@tlsgd(%rip), %rdi
	leaq	x@tlsld(%rip), %rdi
	leaq	x@dtpoff(%rax), %rax
	movq	x@tpoff(%rip), %rax
	leal	x@tpoff(%rax), %eax
	movl	$x@tpoff, %eax
	movabsq	$x@tpoff, %rax
	call	x@tpoff
	jne	x@tpoff
	movq	x@gottpoff(%rax), %rax
	movq	x@gottpoff, %rax
	movq	$x@gottpoff, %rax
	movl	x@gottpoff(%rip), %eax
	leaq	x@gottpoff(%rip), %rax
	subq	x@gottpoff(%rip), %rax
	movq	%rax, x@gottpoff(%rip)
	addq	$1, x@gottpoff(%rip)
	movq	x@gottpoff(%rip), %xmm0
	jmp	*x@gottpoff(%rip)
