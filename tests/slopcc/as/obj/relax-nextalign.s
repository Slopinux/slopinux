# Relaxation: an alignment after an item that changed size must be evaluated again
# in the same pass. Reduced from a random program on which slopas without that gave
# other bytes than GNU as.
.L39:
.L13:
.L10:
	.section .text.b
	.skip 5, 0x90
	jmp .L25
	jne .L16
.L31:
	jmp .L13
	jne .L10
	jl .L29
	jg .L31
	jne .L18
	.p2align 4
	jg .L5
	jbe .L39
	.skip 60, 0x90
	movl $1, %eax
	jmp .L35
	jmp .L39
.L25:
.L18:
	.skip 128, 0x90
.L5:
.L16:
.L29:
.L35:
