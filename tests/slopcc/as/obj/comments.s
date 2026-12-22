# A `#` starts a comment after every kind of operand, with and without a space before it, but
	# not in a string literal (nor does `;` separate statements there).
#no space
y:# after a label
1:	# after a numeric label
z: w:	nop	# after labels and an instruction
	movl	%eax, %ecx # after a register; not a statement
	movl	%eax, %ecx# without a space
	movl	%eax , %ecx ;	nop # spaces before `,` and `;`
	incl	%eax	# one operand
	setne	%al # 8 bits
	shll	%cl, %eax # %cl
	movaps	%xmm1, %xmm2 # vector
	fxch	%st(1) # x87
	fstp	%st (1) # x87 with a space
	fldl	(%rax) # memory
	movl	$5, %ecx # "unbalanced
	pushq	$5 # immediate
	pushq	$x+4# symbolic immediate
	movl	%ecx, 8(%rax) # displacement and base
	movl	%ecx, (%rax,%rbx,8) # index
	movl	%ecx, x+4 # absolute
	movl	%ecx, x(%rip) # %rip
	movl	%eax, %fs:x@tpoff # thread-local
	movl	%eax, %fs:0# %fs
	call	x # target
	jmp	x # target
	jne	1b# numeric label
	call	*%rax # indirect register
	jmp	*x(%rip) # indirect memory
	rep movsb # prefix
	lock incl (%rax) # prefix
	ret # no operand
	.p2align 4 # alignment
	.p2align 4,,15 # maximum
	.globl	g # directives
	.type	g, @function # type
g:	nop
	.size	g, .-g # size
	.set	s1, g # .set
s2 = g+1 # assignment
	.section	.rodata.cst8,"aM",@progbits,8 # flags
	.quad	x # symbol
	.quad	x+4, 1 # list
	.data# name
	.ascii	"a#b;c", "#" # strings
	.string	"\"#;" # an escaped quote
	.asciz	"\\"# an escaped backslash
	.byte	1, 2# numbers
	.zero	3 # count
	.uleb128 300 # number
	.comm	c, 4, 4 # common
	.local	d # local
	.comm	d, 4, 4
	.ident	"i#d" # ident
