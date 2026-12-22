# The symbols of a .size expression have their place in the symbol table before the symbol named
# first.
	.size	f, .-g
g:	nop
f:	nop
	.size	k, l-m
	.size	.La, .Lb-.Lc
l:	nop
m:	nop
k:	nop
	.section	.rodata.cst8,"aM",@progbits,8
.Lc:	.quad	1
.Lb:	.quad	1
.La:	.quad	1
	.text
	lea	.Lc(%rip), %rax
	lea	.Lb(%rip), %rax
	lea	.La(%rip), %rax
