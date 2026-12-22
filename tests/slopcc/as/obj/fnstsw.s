# fnstsw in both forms, with a relocated memory operand: GNU as sets no x87 property
# bit for it (as for fnstcw)
	.text
	fnstsw	-2(%rbp)
	fnstsw	sw(%rip)
	fnstsw	%ax
	ret
