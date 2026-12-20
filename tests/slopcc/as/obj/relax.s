# Branch relaxation: the short form while the displacement fits in -128..127, growth
# that makes other jumps grow, and jumps over alignment.
	.text
	jmp	.L1
	.zero	127
.L1:
	jmp	.L2
	.zero	128
.L2:
	jmp	.L1
	.zero	120
	jne	.L2
	jmp	.L3
	.zero	124
	je	.L4
.L3:
	nop
	.zero	1
.L4:
	jg	.L5
	jmp	.L6
	.p2align 4
	.zero	110
.L5:
	nop
	.p2align 3
.L6:
	jmp	.L5
	jb	.L1
