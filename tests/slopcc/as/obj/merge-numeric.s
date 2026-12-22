# Numeric labels and `.` in mergeable sections: GNU as names the label itself (.LN^BK for the
# K-th label N, L0^A for `.`) in a PC-relative reference and where there is an addend, and
# the section otherwise. No relocation may lose its symbol.
	.text
	lea	1f(%rip), %rsi
	lea	1f+2(%rip), %rsi
	lea	12f+4(%rip), %rsi
	movq	$2f, %rax
	movq	$2f+8, %rax
	call	2f
	call	2f+4
	jmp	2f
	jne	2f
	.section	.rodata.str1.1,"aMS",@progbits,1
1:	.string	"hello"
12:	.string	"more"
	.section	.rodata.cst8,"aM",@progbits,8
2:	.quad	1
1:	.quad	1b
	.quad	1b+1
	.quad	1f
	.quad	1f+1
	.quad	.
	.quad	.+1
1:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	1
3:	.quad	3b-8
10:	.quad	1
	.data
	.quad	3b, 3b+8
	.text
	movsd	1b(%rip), %xmm0
	movsd	3b(%rip), %xmm0
	movsd	10b(%rip), %xmm0
	call	2b
	jmp	2b
