# Relaxation: a short backward jump spanning an item that grew must be evaluated again
# in the same pass. Reduced from a random program on which slopas without that gave
# other bytes than GNU as.
	.text
.L16:
	.skip 125, 0x90
.L9:
	je .L10
	jl .L16
	jg .L13
	je .L7
	jg .L10
	jmp .L16
	.skip 3, 0x90
	movl $1, %eax
	jg .L16
.L17:
	jne .L17
	jg .L16
	.skip 5, 0x90
.L10:
	jne .L2
	.skip 60, 0x90
	.skip 7, 0x90
	jmp .L9
	.skip 60, 0x90
.L7:
	.p2align 1,,10
.L2:
.L13:
