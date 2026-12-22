# A symbol set to a common symbol (GNU as refuses it), used or not.
	.data
	.set	before, y
	.comm	y, 4, 4
	.set	.Lx, y
	.set	.Lunused, y+4
	.set	.Lchain, .Lx
	.quad	.Lx
