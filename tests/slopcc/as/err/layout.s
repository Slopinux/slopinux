# Errors found after the last line: undefined local labels, values that do not fit
# once the layout is known, .local without a definition
	.text
.La:
	nop
	jmp	.Lb
.Lb:
	.byte	.Lb - .La + 300
	.value	.Lb - .La - 40000
	.quad	.Lnowhere
	jmp	.Lnowhere2
	.local	lonely
	.quad	lonely
