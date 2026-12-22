# The instructions slopcc's floating-point code (14e) emits, in every operand form of
# its contract (disp(%rbp), NAME(%rip), NAME+-N(%rip), disp(%reg)); dump written once
# from GNU as 2.47, the property note included (README §11).
	movss -8(%rbp), %xmm0
	movss %xmm0, -8(%rbp)
	movss x(%rip), %xmm0
	movss %xmm0, x(%rip)
	movss x+8(%rip), %xmm0
	movss %xmm0, x+8(%rip)
	movss x-8(%rip), %xmm0
	movss %xmm0, x-8(%rip)
	movss 16(%rax), %xmm0
	movss %xmm0, 16(%rax)
	movss 8(%r12), %xmm0
	movss %xmm0, 8(%r12)
	movss -8(%rbp), %xmm1
	movss %xmm1, -8(%rbp)
	movss x(%rip), %xmm1
	movss %xmm1, x(%rip)
	movss x+8(%rip), %xmm1
	movss %xmm1, x+8(%rip)
	movss x-8(%rip), %xmm1
	movss %xmm1, x-8(%rip)
	movss 16(%rax), %xmm1
	movss %xmm1, 16(%rax)
	movss 8(%r12), %xmm1
	movss %xmm1, 8(%r12)
	movss -8(%rbp), %xmm2
	movss %xmm2, -8(%rbp)
	movss x(%rip), %xmm2
	movss %xmm2, x(%rip)
	movss x+8(%rip), %xmm2
	movss %xmm2, x+8(%rip)
	movss x-8(%rip), %xmm2
	movss %xmm2, x-8(%rip)
	movss 16(%rax), %xmm2
	movss %xmm2, 16(%rax)
	movss 8(%r12), %xmm2
	movss %xmm2, 8(%r12)
	movss -8(%rbp), %xmm3
	movss %xmm3, -8(%rbp)
	movss x(%rip), %xmm3
	movss %xmm3, x(%rip)
	movss x+8(%rip), %xmm3
	movss %xmm3, x+8(%rip)
	movss x-8(%rip), %xmm3
	movss %xmm3, x-8(%rip)
	movss 16(%rax), %xmm3
	movss %xmm3, 16(%rax)
	movss 8(%r12), %xmm3
	movss %xmm3, 8(%r12)
	movss -8(%rbp), %xmm4
	movss %xmm4, -8(%rbp)
	movss x(%rip), %xmm4
	movss %xmm4, x(%rip)
	movss x+8(%rip), %xmm4
	movss %xmm4, x+8(%rip)
	movss x-8(%rip), %xmm4
	movss %xmm4, x-8(%rip)
	movss 16(%rax), %xmm4
	movss %xmm4, 16(%rax)
	movss 8(%r12), %xmm4
	movss %xmm4, 8(%r12)
	movss -8(%rbp), %xmm5
	movss %xmm5, -8(%rbp)
	movss x(%rip), %xmm5
	movss %xmm5, x(%rip)
	movss x+8(%rip), %xmm5
	movss %xmm5, x+8(%rip)
	movss x-8(%rip), %xmm5
	movss %xmm5, x-8(%rip)
	movss 16(%rax), %xmm5
	movss %xmm5, 16(%rax)
	movss 8(%r12), %xmm5
	movss %xmm5, 8(%r12)
	movss -8(%rbp), %xmm6
	movss %xmm6, -8(%rbp)
	movss x(%rip), %xmm6
	movss %xmm6, x(%rip)
	movss x+8(%rip), %xmm6
	movss %xmm6, x+8(%rip)
	movss x-8(%rip), %xmm6
	movss %xmm6, x-8(%rip)
	movss 16(%rax), %xmm6
	movss %xmm6, 16(%rax)
	movss 8(%r12), %xmm6
	movss %xmm6, 8(%r12)
	movss -8(%rbp), %xmm7
	movss %xmm7, -8(%rbp)
	movss x(%rip), %xmm7
	movss %xmm7, x(%rip)
	movss x+8(%rip), %xmm7
	movss %xmm7, x+8(%rip)
	movss x-8(%rip), %xmm7
	movss %xmm7, x-8(%rip)
	movss 16(%rax), %xmm7
	movss %xmm7, 16(%rax)
	movss 8(%r12), %xmm7
	movss %xmm7, 8(%r12)
	movsd -8(%rbp), %xmm0
	movsd %xmm0, -8(%rbp)
	movsd x(%rip), %xmm0
	movsd %xmm0, x(%rip)
	movsd x+8(%rip), %xmm0
	movsd %xmm0, x+8(%rip)
	movsd x-8(%rip), %xmm0
	movsd %xmm0, x-8(%rip)
	movsd 16(%rax), %xmm0
	movsd %xmm0, 16(%rax)
	movsd 8(%r12), %xmm0
	movsd %xmm0, 8(%r12)
	movsd -8(%rbp), %xmm1
	movsd %xmm1, -8(%rbp)
	movsd x(%rip), %xmm1
	movsd %xmm1, x(%rip)
	movsd x+8(%rip), %xmm1
	movsd %xmm1, x+8(%rip)
	movsd x-8(%rip), %xmm1
	movsd %xmm1, x-8(%rip)
	movsd 16(%rax), %xmm1
	movsd %xmm1, 16(%rax)
	movsd 8(%r12), %xmm1
	movsd %xmm1, 8(%r12)
	movsd -8(%rbp), %xmm2
	movsd %xmm2, -8(%rbp)
	movsd x(%rip), %xmm2
	movsd %xmm2, x(%rip)
	movsd x+8(%rip), %xmm2
	movsd %xmm2, x+8(%rip)
	movsd x-8(%rip), %xmm2
	movsd %xmm2, x-8(%rip)
	movsd 16(%rax), %xmm2
	movsd %xmm2, 16(%rax)
	movsd 8(%r12), %xmm2
	movsd %xmm2, 8(%r12)
	movsd -8(%rbp), %xmm3
	movsd %xmm3, -8(%rbp)
	movsd x(%rip), %xmm3
	movsd %xmm3, x(%rip)
	movsd x+8(%rip), %xmm3
	movsd %xmm3, x+8(%rip)
	movsd x-8(%rip), %xmm3
	movsd %xmm3, x-8(%rip)
	movsd 16(%rax), %xmm3
	movsd %xmm3, 16(%rax)
	movsd 8(%r12), %xmm3
	movsd %xmm3, 8(%r12)
	movsd -8(%rbp), %xmm4
	movsd %xmm4, -8(%rbp)
	movsd x(%rip), %xmm4
	movsd %xmm4, x(%rip)
	movsd x+8(%rip), %xmm4
	movsd %xmm4, x+8(%rip)
	movsd x-8(%rip), %xmm4
	movsd %xmm4, x-8(%rip)
	movsd 16(%rax), %xmm4
	movsd %xmm4, 16(%rax)
	movsd 8(%r12), %xmm4
	movsd %xmm4, 8(%r12)
	movsd -8(%rbp), %xmm5
	movsd %xmm5, -8(%rbp)
	movsd x(%rip), %xmm5
	movsd %xmm5, x(%rip)
	movsd x+8(%rip), %xmm5
	movsd %xmm5, x+8(%rip)
	movsd x-8(%rip), %xmm5
	movsd %xmm5, x-8(%rip)
	movsd 16(%rax), %xmm5
	movsd %xmm5, 16(%rax)
	movsd 8(%r12), %xmm5
	movsd %xmm5, 8(%r12)
	movsd -8(%rbp), %xmm6
	movsd %xmm6, -8(%rbp)
	movsd x(%rip), %xmm6
	movsd %xmm6, x(%rip)
	movsd x+8(%rip), %xmm6
	movsd %xmm6, x+8(%rip)
	movsd x-8(%rip), %xmm6
	movsd %xmm6, x-8(%rip)
	movsd 16(%rax), %xmm6
	movsd %xmm6, 16(%rax)
	movsd 8(%r12), %xmm6
	movsd %xmm6, 8(%r12)
	movsd -8(%rbp), %xmm7
	movsd %xmm7, -8(%rbp)
	movsd x(%rip), %xmm7
	movsd %xmm7, x(%rip)
	movsd x+8(%rip), %xmm7
	movsd %xmm7, x+8(%rip)
	movsd x-8(%rip), %xmm7
	movsd %xmm7, x-8(%rip)
	movsd 16(%rax), %xmm7
	movsd %xmm7, 16(%rax)
	movsd 8(%r12), %xmm7
	movsd %xmm7, 8(%r12)
	addss -8(%rbp), %xmm0
	addss x(%rip), %xmm0
	addss x+8(%rip), %xmm0
	addss x-8(%rip), %xmm0
	addss 16(%rax), %xmm0
	addss 8(%r12), %xmm0
	subss -8(%rbp), %xmm0
	subss x(%rip), %xmm0
	subss x+8(%rip), %xmm0
	subss x-8(%rip), %xmm0
	subss 16(%rax), %xmm0
	subss 8(%r12), %xmm0
	mulss -8(%rbp), %xmm0
	mulss x(%rip), %xmm0
	mulss x+8(%rip), %xmm0
	mulss x-8(%rip), %xmm0
	mulss 16(%rax), %xmm0
	mulss 8(%r12), %xmm0
	divss -8(%rbp), %xmm0
	divss x(%rip), %xmm0
	divss x+8(%rip), %xmm0
	divss x-8(%rip), %xmm0
	divss 16(%rax), %xmm0
	divss 8(%r12), %xmm0
	addsd -8(%rbp), %xmm0
	addsd x(%rip), %xmm0
	addsd x+8(%rip), %xmm0
	addsd x-8(%rip), %xmm0
	addsd 16(%rax), %xmm0
	addsd 8(%r12), %xmm0
	subsd -8(%rbp), %xmm0
	subsd x(%rip), %xmm0
	subsd x+8(%rip), %xmm0
	subsd x-8(%rip), %xmm0
	subsd 16(%rax), %xmm0
	subsd 8(%r12), %xmm0
	mulsd -8(%rbp), %xmm0
	mulsd x(%rip), %xmm0
	mulsd x+8(%rip), %xmm0
	mulsd x-8(%rip), %xmm0
	mulsd 16(%rax), %xmm0
	mulsd 8(%r12), %xmm0
	divsd -8(%rbp), %xmm0
	divsd x(%rip), %xmm0
	divsd x+8(%rip), %xmm0
	divsd x-8(%rip), %xmm0
	divsd 16(%rax), %xmm0
	divsd 8(%r12), %xmm0
	ucomiss -8(%rbp), %xmm0
	ucomiss x(%rip), %xmm0
	ucomiss x+8(%rip), %xmm0
	ucomiss x-8(%rip), %xmm0
	ucomiss 16(%rax), %xmm0
	ucomiss 8(%r12), %xmm0
	ucomisd -8(%rbp), %xmm0
	ucomisd x(%rip), %xmm0
	ucomisd x+8(%rip), %xmm0
	ucomisd x-8(%rip), %xmm0
	ucomisd 16(%rax), %xmm0
	ucomisd 8(%r12), %xmm0
	cvtsi2ssq -8(%rbp), %xmm0
	cvtsi2ssq x(%rip), %xmm0
	cvtsi2ssq x+8(%rip), %xmm0
	cvtsi2ssq x-8(%rip), %xmm0
	cvtsi2ssq 16(%rax), %xmm0
	cvtsi2ssq 8(%r12), %xmm0
	cvtsi2sdq -8(%rbp), %xmm0
	cvtsi2sdq x(%rip), %xmm0
	cvtsi2sdq x+8(%rip), %xmm0
	cvtsi2sdq x-8(%rip), %xmm0
	cvtsi2sdq 16(%rax), %xmm0
	cvtsi2sdq 8(%r12), %xmm0
	cvtss2sd -8(%rbp), %xmm0
	cvtss2sd x(%rip), %xmm0
	cvtss2sd x+8(%rip), %xmm0
	cvtss2sd x-8(%rip), %xmm0
	cvtss2sd 16(%rax), %xmm0
	cvtss2sd 8(%r12), %xmm0
	cvtsd2ss -8(%rbp), %xmm0
	cvtsd2ss x(%rip), %xmm0
	cvtsd2ss x+8(%rip), %xmm0
	cvtsd2ss x-8(%rip), %xmm0
	cvtsd2ss 16(%rax), %xmm0
	cvtsd2ss 8(%r12), %xmm0
	cvttss2siq -8(%rbp), %rax
	cvttss2siq x(%rip), %rax
	cvttss2siq x+8(%rip), %rax
	cvttss2siq x-8(%rip), %rax
	cvttss2siq 16(%rax), %rax
	cvttss2siq 8(%r12), %rax
	cvttsd2siq -8(%rbp), %rax
	cvttsd2siq x(%rip), %rax
	cvttsd2siq x+8(%rip), %rax
	cvttsd2siq x-8(%rip), %rax
	cvttsd2siq 16(%rax), %rax
	cvttsd2siq 8(%r12), %rax
	fldt -8(%rbp)
	fldt x(%rip)
	fldt x+8(%rip)
	fldt x-8(%rip)
	fldt 16(%rax)
	fldt 8(%r12)
	flds -8(%rbp)
	flds x(%rip)
	flds x+8(%rip)
	flds x-8(%rip)
	flds 16(%rax)
	flds 8(%r12)
	fldl -8(%rbp)
	fldl x(%rip)
	fldl x+8(%rip)
	fldl x-8(%rip)
	fldl 16(%rax)
	fldl 8(%r12)
	fildq -8(%rbp)
	fildq x(%rip)
	fildq x+8(%rip)
	fildq x-8(%rip)
	fildq 16(%rax)
	fildq 8(%r12)
	fstpt -8(%rbp)
	fstpt x(%rip)
	fstpt x+8(%rip)
	fstpt x-8(%rip)
	fstpt 16(%rax)
	fstpt 8(%r12)
	fstps -8(%rbp)
	fstps x(%rip)
	fstps x+8(%rip)
	fstps x-8(%rip)
	fstps 16(%rax)
	fstps 8(%r12)
	fstpl -8(%rbp)
	fstpl x(%rip)
	fstpl x+8(%rip)
	fstpl x-8(%rip)
	fstpl 16(%rax)
	fstpl 8(%r12)
	fistpq -8(%rbp)
	fistpq x(%rip)
	fistpq x+8(%rip)
	fistpq x-8(%rip)
	fistpq 16(%rax)
	fistpq 8(%r12)
	fnstcw -8(%rbp)
	fnstcw x(%rip)
	fnstcw x+8(%rip)
	fnstcw x-8(%rip)
	fnstcw 16(%rax)
	fnstcw 8(%r12)
	fldcw -8(%rbp)
	fldcw x(%rip)
	fldcw x+8(%rip)
	fldcw x-8(%rip)
	fldcw 16(%rax)
	fldcw 8(%r12)
	fadd %st(1), %st
	fsub %st(1), %st
	fmul %st(1), %st
	fdiv %st(1), %st
	fucomip %st(1), %st
	fstp %st(0)
	setp %cl
	setnp %cl
	movzbl %cl, %ecx
	movl $0, %eax
	movl $1, %eax
	movl $2, %eax
	movl $3, %eax
	movl $4, %eax
	movl $5, %eax
	movl $6, %eax
	movl $7, %eax
	movl $8, %eax
