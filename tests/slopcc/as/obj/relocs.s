# Relocations: every kind slopas writes; local labels through the section symbol,
# labels in mergeable sections kept when the addend is not 0; calls and jumps.
	.section	.rodata.str1.1,"aMS",@progbits,1
.LC0:
	.string	"x"
.LC1:
	.string	"yz"
	.section	.rodata
.Ltab:
	.quad	ext+8
	.long	ext
	.value	ext
	.byte	ext
	.quad	.LC1
	.quad	.LC1+1
	.quad	.Ltab+4
	.long	.Lb-.La
	.long	later - .Ltab
later:
	.text
	movl	$ext, %eax
	movq	$ext, %rax
	pushq	$ext
	movl	ext(,%rax,8), %ecx
	leal	ext(%rax), %eax
	leaw	ext+2(,%rbx,2), %ax
	leaq	ext(%rax), %rax
	movq	ext+16(%rip), %rax
	leaq	.LC0(%rip), %rdi
	leaq	.LC1(%rip), %rdi
	leaq	.LC1+1(%rip), %rdi
	movl	$.LC1, %esi
	leaq	.Ltab(%rip), %rsi
	movl	$5, .Ltab(%rip)
	leaq	here(%rip), %rax
	call	ext
	call	gfn
	call	here
	call	.Lcold
	jmp	ext
	je	wfn
	jmp	.Lcold
	jne	gfn
.La:
	nop
.Lb:
	movl	$.Lb-.La, %eax
	addq	$.Lb-.La, %rax
	.globl	gfn
gfn:
here:
	ret
	.weak	wfn
wfn:
	ret
	.section	.text.unlikely,"ax",@progbits
.Lcold:
	call	here
	jmp	here
	ud2
