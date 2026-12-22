# .L names that are never defined and that no relocation uses: written only with .globl or .weak.
	.type	.Lt, @object
	.hidden	.Lh
	.set	.La, .Lb
	.globl	.Lg
	.weak	.Lw
	.weak	w
	.set	.Lc, w
	.weak	unused
