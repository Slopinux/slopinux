# Directives outside the supported set, and wrong arguments (continued)
	.string	"abc
	.ascii	"\x123"
	.ascii	"\q"
	.ascii	"\400"
	.globl
	.type	f, @gnu_indirect_function
	.size	f
	.uleb128	sym
	.base64	"$$$$"
	.bss
	.byte	1
	.quad	sym
	movl	$1, %eax
	.text
	.ident
	.p2align	3, 300
	.macro	m
