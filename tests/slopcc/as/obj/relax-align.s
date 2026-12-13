# Relaxation across an alignment: the first jump grows in the first pass; the second
# jump's target lies behind a .p2align that absorbs the growth, so GNU as does not move
# the target by the growth so far and the second jump stays short.
	.text
	jmp	.Lfar
	jmp	.Lt
	.zero	108
	nop
	.p2align 4
	.zero	4
.Lt:
	nop
	.zero	200
.Lfar:
	ret
