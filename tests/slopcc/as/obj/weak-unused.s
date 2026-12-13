# An undefined .weak symbol that nothing refers to is not written, also with a .type or
# a visibility (GNU as); one that is referred to, before or after the .weak, or defined
# is written, and so is an undefined .globl symbol that nothing refers to
	.weak	unused1
	.weak	unused2
	.type	unused2, @function
	.weak	unused3
	.hidden	unused3
	.weak	used1
	.quad	used1
	.quad	used2
	.weak	used2
	.weak	def1
def1:
	ret
	.globl	glob1
	.weak	unused4
