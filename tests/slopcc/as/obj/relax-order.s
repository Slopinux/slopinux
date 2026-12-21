# GNU as relaxes in address order, one pass after another, and never shrinks a jump.
# Pass 1: jmp .Lfar grows (alignment absorbs it); jmp .LT, 129 bytes back, grows.
# Pass 2: jmp .Lk now sees its target 3 bytes further (130) and grows; .LT moves 3
# bytes up and the alignment absorbs that too, so jmp .LT would now fit in the short
# form (-126) -- but stays near. The smallest layout would make it short.
	.text
	jmp	.Lk
	.zero	125
.LT:
	jmp	.Lfar
.Lk:
	.p2align 4
	.zero	110
	jmp	.LT
	.zero	200
.Lfar:
	ret
