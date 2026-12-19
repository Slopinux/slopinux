# x87 feature bit (fucomip, fcmov) and the XMM bit.
	fucomip	%st(1), %st
	fcmovne	%st(1), %st
	addsd	%xmm1, %xmm0
