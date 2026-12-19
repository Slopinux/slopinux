# Type and size of .set aliases: what the target has at the .set; what it gets later only for an
# alias without an offset of a symbol that was not yet defined there.
	.data
	.set	early, t
	.set	early4, t+4
	.set	chain, early
	.set	chain4, early4
	.set	own, t
	.type	own, @notype
	.size	own, 3
	.type	t, @object
	.size	t, 8
t:	.quad	1
	.set	after, t
	.set	after4, t+4
u:	.quad	1
	.set	before, u
	.set	before4, u+4
	.type	u, @object
	.size	u, 8
	.set	last4, u+4
	.set	far3, far2
	.set	far2, far1
	.set	far1, v
	.type	v, @object
	.size	v, 4
v:	.long	1
	.size	zero, 0
	.set	zero, v
	.set	retyped, v
	.type	retyped, @function
	.size	retyped, 2
	.section	.tdata,"awT",@progbits
	.set	tearly, tt
	.set	tearly4, tt+4
	.type	tt, @object
	.size	tt, 8
tt:	.quad	1
	.set	tafter, tt
	.set	tafter4, tt+4
tu:	.quad	1
	.set	tbefore, tu
	.set	tbefore4, tu+4
	.type	tu, @object
	.size	tu, 8
	.text
	.set	fearly, f
	.set	fearly1, f+1
	.type	o, @object
	.set	o, f
	.type	f, @function
f:	nop
	ret
	.size	f, .-f
	.set	fafter1, f+1
	.globl	fg
	.set	fg, f
