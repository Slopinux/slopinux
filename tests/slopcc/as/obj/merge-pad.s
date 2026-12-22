# GNU as fills a mergeable section at its end up to a multiple of the largest power of 2 that
# divides its entry size: zeros, or NOPs in code. The section's alignment does not change.
	.section	.rodata.cst8,"aM",@progbits,8
	.long	1
a8:
	.section	.rodata.cst16,"aM",@progbits,16
	.quad	1, 2, 3
	.byte	4
	.section	.rodata.str4.4,"aMS",@progbits,4
	.align	4
	.long	65, 0
	.byte	1
	.section	.rodata.str1.1,"aMS",@progbits,1
	.byte	1
	.section	entry12,"aM",@progbits,12
	.byte	1
	.section	entry3,"aM",@progbits,3
	.byte	1
	.section	entry24,"aM",@progbits,24
	.byte	1
	.balign	2
	.section	full,"aM",@progbits,8
	.quad	1
	.section	empty,"aM",@progbits,8
	.section	written,"awM",@progbits,8
	.value	1
	.section	code,"axM",@progbits,8
	nop
	.section	code2,"axM",@progbits,8
	.byte	1
	.section	code3,"axM",@progbits,16
	jmp	1f
	nop
1:
	.section	zero,"aM",@nobits,8
	.zero	3
	.section	.comment,"MS",@progbits,1
	.string	"c"
	.section	.rodata.cst8
	.byte	3
	.size	last, .-last
last:	.byte	1
	.text
	lea	a8(%rip), %rax
	lea	last(%rip), %rax
