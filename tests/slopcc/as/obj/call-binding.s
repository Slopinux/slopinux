# The relocation of a call to a global or weak label without an addend: PLT32, except that it is
# PC32 if the target was already a label, and only made global or weak after the call.
before:	nop
	call	before
	call	before+1
	jmp	before
	je	before
	.globl	before
	call	before
wbefore:	nop
	call	wbefore
	.weak	wbefore
	call	wbefore
hbefore:	nop
	call	hbefore
	.hidden	hbefore
	.globl	hbefore
	.globl	declared
declared:	nop
	call	declared
	call	after
	.globl	after
after:	nop
	call	after
	call	later
later:	nop
	.weak	later
	.set	alias, before
	call	alias
	.globl	alias
	.set	local, before
	call	local
	call	undefined
	.section	.text.other,"ax",@progbits
	call	before
	call	wbefore
	call	latest
	.text
latest:	nop
	.section	.text.other
	call	latest
	.globl	latest
	.section	.rodata.cst8,"aM",@progbits,8
m:	.quad	0
	.text
	call	m
	.globl	m
