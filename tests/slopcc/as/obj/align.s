# Alignment padding in code: GNU as's NOP sequences, a leading 0x90 when data came last
# in the section, the maximum skip, an explicit fill, and long padding.
	.text
	ret
	.p2align 4
	ret
	.p2align 4,,10
	ret
	.p2align 4,,10
	.byte	1
	.p2align 3
	movl	$1, %eax
	.align	16
	.byte	2
	.p2align 4,,15
	nop
	.p2align 7
	nop
	.p2align 5,,31
	ret
	.p2align 4,0x90
	ret
	.p2align 3,0xcc
	ret
	.balign 64
	.byte	3
	.data
	.byte	4
	.text
	.p2align 3
	ret
	.p2align 2
	.section	.text.other,"ax",@progbits
	.long	5
	.p2align 3
