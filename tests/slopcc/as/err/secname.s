# A section's name is refused as a symbol in every place a symbol can appear, also when
# the section comes later in the file; a name that is never a section stays a symbol
	.text
	jmp	.text
	.data
	.quad	.data
	.quad	.later+8
	movq	$.bss, %rax
	leaq	.rodata(%rip), %rax
	call	.text.x
	movl	.rodata.cst8(%rax), %ecx
	.long	.text.y - .
	.globl	.data.a
	.weak	.data.b
	.type	.data.c, @object
	.hidden	.data.d
	.set	alias, .data.e
	.size	.data.f, 8
	.comm	.data.g, 8, 8
	.quad	.never
	.section .later,"a"
	.section .text.x,"ax",@progbits
	.section .rodata
	.section .rodata.cst8,"aM",@progbits,8
	.section .text.y,"ax",@progbits
	.section .data.a,"aw"
	.section .data.b,"aw"
	.section .data.c,"aw"
	.section .data.d,"aw"
	.section .data.e,"aw"
	.section .data.f,"aw"
	.section .data.g,"aw"
