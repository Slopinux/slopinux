# The type @object on a common symbol, named before or after it, and the same visibility twice.
	.type	before, @object
	.comm	before, 4, 4
	.comm	after, 8, 8
	.type	after, @object
	.local	lbefore
	.type	lbefore, @object
	.comm	lbefore, 4, 4
	.local	lafter
	.comm	lafter, 8, 8
	.type	lafter, @object
	.hidden	after
	.hidden	after
	.globl	before
	.text
	movl	before(%rip), %eax
	movl	lafter(%rip), %eax
