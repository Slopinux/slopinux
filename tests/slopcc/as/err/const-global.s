# A global or weak constant used before its value is known: GNU as writes a relocation
	.globl	k
	.data
	.quad	k
	.quad	local
	.globl	wx
	wx = local
	lx = wx
	.text
	movl	$wx, %eax
	movl	$lx, %eax
	movl	$local, %eax
	lea	local(%rip), %rax
	.set	k, 0x1234
	.set	local, 0x1234
	.globl	known
	.set	known, 5
	movl	$known, %eax
	.long	known
