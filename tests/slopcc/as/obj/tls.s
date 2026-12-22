# Thread-local storage: sections, symbol types, @tpoff, @gottpoff and @dtpoff. GNU as makes an
# undefined _GLOBAL_OFFSET_TABLE_ symbol at the first operator, and names the symbol
# itself in every relocation, never its section.
	.text
	.globl	get
	.type	get, @function
get:
# the thread pointer, and local-exec access to defined and undefined symbols
	movq	%fs:0, %rax
	addq	$counter@tpoff, %rax
	leaq	counter@tpoff(%rax), %rcx
	movq	$counter@tpoff, %rdx
	movl	%fs:counter@tpoff, %eax
	movl	%eax, %fs:counter@tpoff+4
	movl	$1, %fs:4+counter@tpoff
	movl	$ext, %fs:other@tpoff-8
	cmpb	$0, %fs:other@tpoff(%rax)
	movzbl	%fs:bytes@tpoff+3(,%rcx,8), %eax
	movups	%xmm0, %fs:bytes@tpoff+16
	pushq	%fs:shared@tpoff
	pushq	$shared@tpoff
	call	*%fs:hook@tpoff
	lock xaddl %eax, %fs:counter@tpoff
	lock cmpxchgq %rcx, %fs:shared@tpoff
	xchgl	%eax, %fs:(counter@tpoff)
	imulq	$3, %fs:shared@tpoff, %rax
# initial exec, as GCC writes it for an extern variable
	movq	other@gottpoff(%rip), %rax
	addq	other@gottpoff(%rip), %r9
	mov	counter@gottpoff+8(%rip), %rcx
	movl	%fs:(%rax), %eax
# .L labels and .set aliases in a thread-local section are kept and named too
	movl	%fs:.Lhidden@tpoff, %eax
	movl	%fs:.Lhidden@tpoff+4, %eax
	movl	%fs:alias@tpoff, %eax
	movl	%fs:galias@tpoff+1, %eax
	movl	%fs:weakvar@tpoff, %eax
	ret
	.size	get, .-get
	.section	.tbss,"awT",@nobits
	.align 4
	.type	counter, @object
	.size	counter, 8
counter:
	.zero	8
	.globl	shared
	.hidden	shared
shared:
	.zero	8
.Lhidden:
	.zero	8
	.section	.tbss.bytes,"awT",@nobits
	.p2align 5
bytes:
	.zero	37
	.size	bytes, .-bytes
	.section	.tdata,"awT",@progbits
	.type	typed, @notype
typed:
	.long	42
	.weak	weakvar
weakvar:
	.quad	ext, 0
	.section	.tdata.x,"awT"
	.set	alias, typed
	.globl	galias
	.set	galias, typed+4
	.byte	1
	.section	.tdata
	.byte	2
	.type	other, @object
	.weak	hook
	.section	.rodata
	.quad	1, typed@dtpoff, other@dtpoff+8
	.long	galias-typed
