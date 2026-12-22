# The location counter in expressions: data, differences, counts, sizes, jumps and symbols set
# to it. A symbol may also have the name `.`, which does not change what `.` is there.
	.data
l:	.long	. - l
	.long	.-l, .-l
	.quad	., .+8, .-8
	.byte	.-l
	.value	(.)-l
	.zero	.-l
	.skip	.-l+1, 7
	.fill	.-l, 1, 3
	.uleb128 .-l
	.p2align 3,,.-l
	.set	s, .
	.set	s4, .+4
	.equ	e, .-4
a = .
b=.+2
	.long	a-l, s4-l, .-a, .-b
	.size	l, .-l
	.text
f:	nop
	jmp	.
	jmp	.+4
	jne	.-1
	call	.
	lea	.(%rip), %rax
	lea	.+4(%rip), %rax
	movq	$., %rax
	movl	$.-f, %eax
	jmp	*.(%rip)
	.globl	t
	.set	t, .
	nop
	.size	f, . - f
	.data
	.globl	.
.:	.byte	1
	.long	.-l
