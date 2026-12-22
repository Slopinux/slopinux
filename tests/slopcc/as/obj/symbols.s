# Symbols: binding, type, visibility, size, common and local common symbols, .set and
# =, the FILE symbol; the order of the symbol table.
	.file	"symbols.c"
	.text
	.globl	fn
	.type	fn, @function
fn:
	call	ext_fn
	ret
	.size	fn, .-fn
	.type	lfn, %function
lfn:
	ret
	.size	lfn, 1
	.weak	wk
	.hidden	wk
wk:
	nop
	.globl	prot
	.protected	prot
prot:
	.globl	intl
	.internal	intl
intl:
	.data
	.globl	obj
	.type	obj, @object
	.size	obj, 8
obj:
	.quad	ext_data
	.local	lc1
	.comm	lc1,16,8
	.comm	gc,24,16
	.local	lc2
	.comm	lc2,4,4
	.set	alias, obj
	.set	alias4, obj+4
	.equ	ten, 10
	eleven = ten + 1
	.globl	galias
	galias = lfn
	.long	ten, eleven
	.bss
	.zero	2
	.weak	wundef
	.quad	0
	.data
	.quad	wundef
