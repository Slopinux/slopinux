# Numeric local labels 0, 10 and 99 (single- and two-digit spellings)
	.text
0:	nop
	jmp	0b
	jmp	0f
0:	nop
10:	nop
	jmp	10b
	jmp	10f
10:	nop
	jmp	99f
99:	ret
	jmp	99b
