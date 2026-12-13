# A near jump to a local label whose displacement does not fit in 32 bits (GNU as:
# "jump target out of range")
	.text
.L1:
	nop
	jmp	.L1+0x100000000
	je	.L1-0x100000000
	call	.L1+0x100000000
	nop
