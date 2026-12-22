# fnstsw takes a 16-bit memory operand or %ax. Refused: other operands, no operand
# (GNU as assumes %ax), suffixes, the waiting form fstsw (GNU accepts fnstsww, fstsw)
	fnstsw
	fnstsw	%eax
	fnstsw	%al
	fnstsw	%bx
	fnstsw	%r8w
	fnstsw	$1
	fnstsw	%ax, %bx
	fnstsw	%st
	fnstsw	%xmm0
	fnstsws	(%rax)
	fnstsww	(%rax)
	fstsw	%ax
	fnstsw	(%eax)
