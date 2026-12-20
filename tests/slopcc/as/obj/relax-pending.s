# Relaxation: a forward jump held back by an alignment that grew must be looked at
# again in the next pass. Reduced from a random program on which slopas without that
# second look gave other bytes than GNU as.
	.text
.L22:
.L16:
.L20:
	jne .L18
.L21:
	jbe .L22
	jl .L15
.L2:
	jl .L16
.L3:
	jmp .L2
	jbe .L12-3
	je .L14
.L9:
	ret
	jl .L11
	.skip 1, 0x90
	.byte 1
	jbe .L8
	jmp .L3
	jne .L18
.L8:
	ret
	jl .L22
	.skip 7, 0x90
.L7:
	jne .L15
	.p2align 4,,20
	.skip 120, 0x90
.L12:
.L18:
.L13:
	ret
	je .L22
	je .L21
	.skip 125, 0x90
	jg .L10
	jmp .L22
	jmp .L11+131
	jg .L16+11
	jg .L8
	.skip 1, 0x90
	je .L20
	je .L9
	jmp .L9
	ret
	jg .L21
	jl .L13
	jl .L7
	.skip 60, 0x90
	jg .L13
.L11:
	.p2align 2,,9
.L10:
.L15:
.L14:
