# What GNU as refuses for common symbols or takes from .comm: .size, .type, .weak
	.comm	size1, 16, 8
	.size	size1, 8
	.size	size2, 8
	.comm	size2, 16, 8
	.local	size3
	.comm	size3, 16, 8
	.size	size3, 8
	.set	a, .Lc
	.size	.Lc, 0
	.local	.Lc
	.comm	.Lc, 16, 8
	.comm	type1, 16, 8
	.type	type1, @function
	.comm	type2, 16, 8
	.type	type2, @notype
	.type	type3, @function
	.comm	type3, 16, 8
	.local	type4
	.comm	type4, 16, 8
	.type	type4, @function
	.type	type5, @object
	.comm	type5, 16, 8
	.weak	weak1
	.comm	weak1, 16, 8
	.comm	weak2, 16, 8
	.weak	weak2
