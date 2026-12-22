# Directives outside the supported set, and wrong arguments
	.cfi_startproc
	.loc	1 2 3
	.file	1 "x.c"
	.section	.foo
	.section	.x,"axq",@progbits
	.section	.y,"aM",@progbits
	.section	.z,"a",@nobits,4
	.text	1
	.byte	256
	.value	-32769
	.long	4294967296
	.p2align	40
	.balign	3
	.p2align	4,,0
	.comm	c1,4
	.comm	c2,4,3
	.zero	-1
	.fill	1, 9, 0
