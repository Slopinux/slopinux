# Alignment padding after a directive that writes no byte: GNU as counts it as data,
# so the NOP padding starts with a single 0x90 (README §11). Each case in its own section,
# after an instruction; the last one after data and an empty .ascii.
	.section .t0,"ax",@progbits
1:	jmp 1b
	.skip 0
	.p2align 4
	.section .t1,"ax",@progbits
1:	jmp 1b
	.skip 0, 0x90
	.p2align 4
	.section .t2,"ax",@progbits
1:	jmp 1b
	.space 0, 7
	.p2align 4
	.section .t3,"ax",@progbits
1:	jmp 1b
	.zero 0
	.p2align 4
	.section .t4,"ax",@progbits
1:	jmp 1b
	.ascii ""
	.p2align 4
	.section .t5,"ax",@progbits
1:	jmp 1b
	.fill 0, 1, 5
	.p2align 4
	.section .t6,"ax",@progbits
1:	jmp 1b
	.fill 2, 0, 0
	.p2align 4
	.section .t9,"ax",@progbits
	.byte 1
	nop
	.ascii ""
	.p2align 4
